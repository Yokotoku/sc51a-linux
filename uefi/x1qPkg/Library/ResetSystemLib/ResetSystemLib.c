/** @file
  x1q (SC-51A) ResetSystemLib (Claude c12).

  Linux boots with efi=noruntime and powers off with PSCI SYSTEM_OFF (works;
  the old "reboot after poweroff" was the PMIC powering back on from USB
  power). This library therefore mostly matters before the OS:

    - Before EndOfDxe: shutdown requests are IGNORED at the gRT->ResetSystem
      entry (wrapper installed when the Reset Arch protocol appears), i.e.
      before reset notifications tear drivers down. The only known caller
      is Qualcomm PmicDxe's power-key hold check ("Invalid pwrkey press.
      Shutting down!"), which can never pass in this boot chain because the
      Samsung bootloader waits on its warning screen while the key is held.
    - After EndOfDxe (Boot Manager "Power Off", UnableToBoot): PSCI
      SYSTEM_OFF, then PS_HOLD deassert as a fallback. No SPMI.
    - Cold/warm reset: PSCI SYSTEM_RESET.
    - Runtime (OS present, only if the OS uses EFI runtime services): only
      the PS_HOLD page (registered as EFI_MEMORY_RUNTIME MMIO) is written.

  Only the HwResetSystemLib instance (ResetSystemRuntimeDxe) installs the
  events and the runtime mapping (X1Q_RESET_RUNTIME_OWNER).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <PiDxe.h>

#include <IndustryStandard/ArmStdSmc.h>

#include <Guid/EventGroup.h>

#include <Protocol/Reset.h>

#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>


#define QCOM_PS_HOLD_REGISTER   0x0C264000
#define QCOM_PS_HOLD_PAGE       0x0C264000
#define QCOM_PS_HOLD_PAGE_SIZE  SIZE_4KB

//
// Runtime state. These live in the RuntimeServicesData of the owning image,
// which the OS maps for runtime calls.
//
STATIC BOOLEAN  mAtRuntime;
STATIC BOOLEAN  mPsHoldRuntimeMapped;
 #ifdef X1Q_RESET_RUNTIME_OWNER
STATIC BOOLEAN           mEndOfDxe;
STATIC EFI_RESET_SYSTEM  mOrigResetSystem;
STATIC VOID              *mResetArchRegistration;
 #endif
STATIC UINTN    mPsHoldAddress = QCOM_PS_HOLD_REGISTER;

#ifdef X1Q_RESET_RUNTIME_OWNER

/**
  EndOfDxe: driver dispatch is over, BDS is running. Shutdown requests after
  this point are real (Boot Manager "Power Off", UnableToBoot).
**/
STATIC
VOID
EFIAPI
X1qEndOfDxeNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mEndOfDxe = TRUE;
}

/**
  ExitBootServices: latch the runtime flag only.
  Must not call SPMI, boot services or DEBUG (legacy v35 hung here).
**/
STATIC
VOID
EFIAPI
X1qExitBootServicesNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  mAtRuntime = TRUE;
}

/**
  SetVirtualAddressMap: keep the PS_HOLD pointer valid if the OS uses it.
  (Linux on this device boots with efi=novamap, so normally not called.)
**/
STATIC
VOID
EFIAPI
X1qVirtualAddressChangeNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (mPsHoldRuntimeMapped) {
    gRT->ConvertPointer (0, (VOID **)&mPsHoldAddress);
  }

  if (mOrigResetSystem != NULL) {
    gRT->ConvertPointer (0, (VOID **)&mOrigResetSystem);
  }
}

/**
  gRT->ResetSystem wrapper (c12).

  Qualcomm PmicDxe's power-key hold check ("Invalid pwrkey press. Shutting
  down!") always fails in this boot chain. The stock ResetSystem runs all
  reset notifications (drivers tear down) *before* the platform
  ResetShutdown(), so ignoring it there (c11) left drivers torn down and the
  boot died with a CPU exception. Drop such early shutdown requests here,
  before any notification runs.
**/
STATIC
VOID
EFIAPI
X1qResetSystemWrapper (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  if (!mAtRuntime && !mEndOfDxe && (ResetType == EfiResetShutdown)) {
    DEBUG ((DEBUG_ERROR, "c12 x1q: early shutdown request IGNORED (before reset notifications)\n"));
    return;
  }

  mOrigResetSystem (ResetType, ResetStatus, DataSize, ResetData);
}

/**
  The Reset Architectural Protocol is installed by ResetSystemRuntimeDxe
  right after it set gRT->ResetSystem. Wrap that pointer.
**/
STATIC
VOID
EFIAPI
X1qResetArchNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  VOID  *Interface;

  if (mOrigResetSystem != NULL) {
    return;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiResetArchProtocolGuid, NULL, &Interface))) {
    return;
  }

  mOrigResetSystem   = gRT->ResetSystem;
  gRT->ResetSystem   = X1qResetSystemWrapper;
  gRT->Hdr.CRC32     = 0;
  gBS->CalculateCrc32 ((UINT8 *)&gRT->Hdr, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
  gBS->CloseEvent (Event);

  DEBUG ((DEBUG_ERROR, "c12 x1q: gRT->ResetSystem wrapped (orig %p)\n", mOrigResetSystem));
}

/**
  Register the PS_HOLD page as runtime MMIO so that it is included in the
  UEFI memory map with EFI_MEMORY_RUNTIME.
**/
STATIC
EFI_STATUS
X1qMapPsHoldForRuntime (
  VOID
  )
{
  EFI_STATUS                       Status;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Desc;

  Status = gDS->GetMemorySpaceDescriptor (QCOM_PS_HOLD_PAGE, &Desc);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  DEBUG ((
    DEBUG_ERROR,
    "c12 PSHOLD gcd type=%d base=%lx len=%lx cap=%lx attr=%lx\n",
    Desc.GcdMemoryType,
    Desc.BaseAddress,
    Desc.Length,
    Desc.Capabilities,
    Desc.Attributes
    ));

  if (Desc.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
    Status = gDS->AddMemorySpace (
                    EfiGcdMemoryTypeMemoryMappedIo,
                    QCOM_PS_HOLD_PAGE,
                    QCOM_PS_HOLD_PAGE_SIZE,
                    EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else if (Desc.GcdMemoryType != EfiGcdMemoryTypeMemoryMappedIo) {
    return EFI_UNSUPPORTED;
  } else {
    Status = gDS->SetMemorySpaceCapabilities (
                    QCOM_PS_HOLD_PAGE,
                    QCOM_PS_HOLD_PAGE_SIZE,
                    Desc.Capabilities | EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  return gDS->SetMemorySpaceAttributes (
                QCOM_PS_HOLD_PAGE,
                QCOM_PS_HOLD_PAGE_SIZE,
                EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                );
}

#endif // X1Q_RESET_RUNTIME_OWNER

EFI_STATUS
EFIAPI
X1qResetSystemLibConstructor (
  VOID
  )
{
 #ifdef X1Q_RESET_RUNTIME_OWNER
  EFI_STATUS  Status;
  EFI_EVENT   Event;

  if (gBS == NULL) {
    return EFI_SUCCESS;
  }

  Status               = X1qMapPsHoldForRuntime ();
  mPsHoldRuntimeMapped = !EFI_ERROR (Status);
  DEBUG ((DEBUG_ERROR, "c12 PSHOLD runtime map %r\n", Status));

  Status = gBS->CreateEvent (
                  EVT_SIGNAL_EXIT_BOOT_SERVICES,
                  TPL_NOTIFY,
                  X1qExitBootServicesNotify,
                  NULL,
                  &Event
                  );
  DEBUG ((DEBUG_ERROR, "c12 EBS event %r\n", Status));

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  X1qEndOfDxeNotify,
                  NULL,
                  &gEfiEndOfDxeEventGroupGuid,
                  &Event
                  );
  DEBUG ((DEBUG_ERROR, "c12 EndOfDxe event %r\n", Status));

  Status = gBS->CreateEvent (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  X1qResetArchNotify,
                  NULL,
                  &Event
                  );
  if (!EFI_ERROR (Status)) {
    Status = gBS->RegisterProtocolNotify (&gEfiResetArchProtocolGuid, Event, &mResetArchRegistration);
  }
  DEBUG ((DEBUG_ERROR, "c12 ResetArch notify %r\n", Status));

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  X1qVirtualAddressChangeNotify,
                  NULL,
                  &gEfiEventVirtualAddressChangeGuid,
                  &Event
                  );
  DEBUG ((DEBUG_ERROR, "c12 VAC event %r\n", Status));

 #endif

  return EFI_SUCCESS;
}

VOID
EFIAPI
ResetCold (
  VOID
  )
{
  ARM_MONITOR_ARGS  Args = { 0 };

  Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET;
  ArmMonitorCall (&Args);
}

VOID
EFIAPI
ResetWarm (
  VOID
  )
{
  ResetCold ();
}

VOID
EFIAPI
ResetShutdown (
  VOID
  )
{
  if (mAtRuntime) {
    //
    // OS present: nothing but the runtime-mapped PS_HOLD page and our own
    // data is accessible. No DEBUG, no gBS, no SPMI.
    //
    if (!mPsHoldRuntimeMapped) {
      return;
    }

    MmioWrite32 (mPsHoldAddress, 0);
    MicroSecondDelay (2000000);
    //
    // Still alive: return so the OS can try its own fallback.
    //
    return;
  }

  //
  // Pre-boot path.
  //
 #ifdef X1Q_RESET_RUNTIME_OWNER
  if (!mEndOfDxe) {
    //
    // During DXE dispatch the only known caller is Qualcomm PmicDxe's power
    // key hold check ("Invalid pwrkey press. Shutting down!"). In this boot
    // chain it always fails: the Samsung bootloader holds its warning screen
    // while the key is pressed, so the key is always released by the time
    // our PmicDxe runs. Honouring it made every power-key boot fail (and the
    // old SPMI shutdown path hung there). Ignore and continue booting.
    // Side effect: other early shutdown requests (e.g. low battery) are
    // ignored as well.
    //
    DEBUG ((DEBUG_ERROR, "c12 x1q: shutdown request before EndOfDxe IGNORED\n"));
    return;
  }
 #endif

  //
  // BDS / Boot Manager "Power Off": PSCI SYSTEM_OFF. Verified from Linux:
  // TZ programs the PMIC and powers off (POFF reason PS_HOLD). No SPMI here:
  // SPMIDxe calls from some contexts hang on this device.
  //
  DEBUG ((DEBUG_ERROR, "c12 x1q: PSCI SYSTEM_OFF\n"));
  {
    ARM_MONITOR_ARGS  Args = { 0 };

    Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_OFF;
    ArmMonitorCall (&Args);
  }

  DEBUG ((DEBUG_ERROR, "c12 x1q: PSCI SYSTEM_OFF returned, PS_HOLD direct write\n"));
  MmioWrite32 (QCOM_PS_HOLD_REGISTER, 0);
  MicroSecondDelay (10000000);

  CpuDeadLoop ();
}

VOID
EFIAPI
ResetPlatformSpecific (
  IN UINTN  DataSize,
  IN VOID   *ResetData
  )
{
  ResetCold ();
}

VOID
EFIAPI
ResetSystem (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  switch (ResetType) {
    case EfiResetWarm:
      ResetWarm ();
      break;

    case EfiResetCold:
      ResetCold ();
      break;

    case EfiResetShutdown:
      ResetShutdown ();
      return;

    case EfiResetPlatformSpecific:
      ResetPlatformSpecific (DataSize, ResetData);
      return;

    default:
      return;
  }
}
