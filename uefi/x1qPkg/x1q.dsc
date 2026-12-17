##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = x1q
  PLATFORM_GUID                  = 5dc3a957-5537-4b47-9f77-875f1819a508
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/x1qPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = x1qPkg/x1q.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

  #
  # 0 = SM8250
  # 1 = SM8250-AB
  # 2 = SM8250-AC
  #
  SOC_TYPE                       = 0

!include KonaPkg/KonaPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # x1q (2026-11-27, journal #65): in DEBUG builds an ASSERT used to dead-loop (0x2F). Use the breakpoint
  # instead (0x1F): the brk exception goes to the CPU exception handler, which (x1q change in
  # UefiCpuPkg CpuExceptionHandlerLib) shows the dump for 30 s and then resets with PSCI SYSTEM_RESET.
  # Overrides the SiliciumPkg.dsc.inc value (the last definition wins).
  #
!if $(TARGET) == DEBUG
  gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x1F
!endif

  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x9FF90000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Samsung"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"x1q"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Galaxy S20 5G"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"Galaxy_S20_5G_x1q"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"Galaxy S20 5G"

  #
  # Simple Frame Buffer
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1440
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|3200
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferFontScale|5
  gSiliciumPkgTokenSpaceGuid.PcdBootManagerHaltOnNoOs|TRUE
  gEfiMdePkgTokenSpaceGuid.PcdPlatformBootTimeOut|10

  #
  # Platform PEI
  #
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"

[PcdsDynamicDefault]
  #
  # Use the largest GraphicsConsoleDxe text mode instead of the default
  # 80x25 box, which only occupies 640x400 of the 1440x3200 panel.
  #
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutColumn|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutRow|0

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|x1qPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # QCOM Libraries
  #
  ConfigurationMapLib|x1qPkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

  #
  # Reset Libraries
  #
  HwResetSystemLib|x1qPkg/Library/ResetSystemLib/HwResetSystemLib.inf
  ResetSystemLib|x1qPkg/Library/ResetSystemLib/ResetSystemLib.inf

  #
  # Graphics Libraries
  #
  # The Microsoft color-bar device-state banner is a secure-boot/manufacturing
  # indicator. It is drawn on top of the UEFI log and appears as a noisy band
  # on x1q, so disable it for this Linux-first build.
  DisplayDeviceStateLib|MsGraphicsPkg/Library/DisplayDeviceStateLibNull/DisplayDeviceStateLibNull.inf

[Components]
  #
  # ACPI Tables
  #
  #x1q/AcpiTables.inf
