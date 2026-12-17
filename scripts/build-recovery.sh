#!/bin/bash
# SPDX-License-Identifier: MIT
# Build Linux (Image + X1Q.DTB) from claude/work/linux-7.2.12 and package a
# recovery-partition FAT32 ESP as an Odin AP tar (recovery.img only).
#
# usage: scripts/build-recovery.sh cNN-rec-short-desc <init-script> [--no-kernel-build]
#
# env SHIM_EFI=<path>: put this EFI app at \EFI\BOOT\BOOTAA64.EFI and the
#   kernel Image at \LINUX.EFI. (The c04 x1q Linux shim was removed after
#   stable-20261120; recover it from git history if needed.)
#
# The kernel tree is a git repo; its HEAD is recorded. Never writes to the device.
set -euo pipefail
. "$(dirname "$0")/env.sh"

NAME=${1:?usage: build-recovery.sh cNN-rec-desc <init> [--no-kernel-build]}
INIT=${2:?init script path required}
NOBUILD=${3:-}
check_name "$NAME"
case "$NAME" in *-rec-*) ;; *) echo "recovery build name must contain -rec-" >&2; exit 2 ;; esac
[ -f "$INIT" ] || { echo "no such init: $INIT" >&2; exit 1; }

DEST="$OUT/$NAME"
REC="$BUILDS/$NAME"
[ -e "$DEST" ] && { echo "$DEST exists; pick a new name" >&2; exit 1; }
mkdir -p "$DEST" "$REC"

BASE="$ARTIFACTS/initramfs-base"
( cd "$ARTIFACTS" && grep ' ./initramfs-base/' MANIFEST.sha256 | sha256sum -c --quiet )

# The rootfs keeps its modules in /lib/modules/7.2.12. A different
# kernelrelease (e.g. a "-gXXXX" suffix from CONFIG_LOCALVERSION_AUTO in this
# git tree) would silently break module loading (r8152 = LAN).
EXPECTED_KREL=${EXPECTED_KREL:-7.2.12}   # c35 debug kernel: 7.2.12-dbg (own module dir)
kmake -s syncconfig >/dev/null
KREL=$(kmake -s kernelrelease)
[ "$KREL" = "$EXPECTED_KREL" ] || { echo "kernelrelease '$KREL' != '$EXPECTED_KREL' (rootfs modules)" >&2; exit 1; }

if [ "$NOBUILD" != "--no-kernel-build" ]; then
  kmake -j"$(nproc)" Image dtbs >"$REC/kernel-build.log" 2>&1 || {
    echo "kernel build failed; see $REC/kernel-build.log" >&2; tail -30 "$REC/kernel-build.log" >&2; exit 1; }
  gzip -9f "$REC/kernel-build.log"
fi
cp "$KSRC/arch/arm64/boot/Image" "$DEST/Image"
grep -aq "Linux version $EXPECTED_KREL " "$DEST/Image" || { echo "Image version string is not $EXPECTED_KREL" >&2; exit 1; }
cp "$KSRC/arch/arm64/boot/dts/qcom/sm8250-samsung-x1q.dtb" "$DEST/X1Q.DTB"
cp "$KSRC/.config" "$REC/kernel.config"
( cd "$KSRC" && git rev-parse HEAD && git status --short ) > "$REC/kernel-commit"

TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
gzip -dc "$BASE/s1-base-INITRD.GZ" | (cd "$TMP" && cpio -idm --quiet)
cp -a "$BASE/add/." "$TMP/"
[ -x "$TMP/sbin/e2fsck" ] || { echo "e2fsck missing in initramfs" >&2; exit 1; }
ln -sf /proc/mounts "$TMP/etc/mtab"
install -m 755 "$INIT" "$TMP/init"
install -m 755 "$CLAUDE_ROOT/initramfs/install-rootfs" "$TMP/sbin/install-rootfs"
( cd "$TMP" && find . -print0 | cpio --null -o -H newc --owner=0:0 --quiet | gzip -9 -n ) > "$DEST/INITRD.GZ"
cp "$INIT" "$REC/init"

BOOT_EFI="$DEST/Image"
EXTRA=()
if [ -n "${SHIM_EFI:-}" ]; then
  cp "$SHIM_EFI" "$DEST/BOOTAA64.EFI"
  BOOT_EFI="$DEST/BOOTAA64.EFI"
  EXTRA=(--root-file "LINUX.EFI=$DEST/Image")
  echo "shim: $(sha256sum "$SHIM_EFI")" > "$REC/shim"
fi

python3 -I "$CLAUDE_ROOT/tools/make_fat32_esp.py" \
  --output "$DEST/recovery.img" \
  --boot-efi "$BOOT_EFI" "${EXTRA[@]}" \
  --initrd "$DEST/INITRD.GZ" \
  --dtb "$DEST/X1Q.DTB" \
  --size-kib "$RECOVERY_ESP_KIB" \
  --partitionless >"$REC/esp.log" 2>&1

tar -C "$DEST" --owner=0 --group=0 -cf "$DEST/$NAME.tar" recovery.img
( cd "$DEST" && sha256sum Image X1Q.DTB INITRD.GZ $( [ -f BOOTAA64.EFI ] && echo BOOTAA64.EFI ) recovery.img "$NAME.tar" ) | tee "$REC/SHA256SUMS"
echo "OK: $DEST/$NAME.tar"
