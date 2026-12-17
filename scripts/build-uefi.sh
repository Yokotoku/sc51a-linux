#!/bin/bash
# SPDX-License-Identifier: MIT
# Build x1q DEBUG UEFI from claude/uefi/x1qPkg and package an Odin AP tar
# (boot.img + vbmeta.img). Output: claude/out/<name>/, record: claude/builds/<name>/
#
# usage: scripts/build-uefi.sh cNN-uefi-short-desc [DEBUG|RELEASE]
#
# This script never writes to the device. Flashing is done by the user (Odin).
set -euo pipefail
. "$(dirname "$0")/env.sh"

NAME=${1:?usage: build-uefi.sh cNN-uefi-desc [DEBUG|RELEASE]}
MODE=${2:-DEBUG}
check_name "$NAME"
case "$NAME" in *-uefi-*) ;; *) echo "UEFI build name must contain -uefi-" >&2; exit 2 ;; esac

DEST="$OUT/$NAME"
REC="$BUILDS/$NAME"
[ -e "$DEST" ] && { echo "$DEST exists; pick a new name" >&2; exit 1; }
mkdir -p "$DEST" "$REC"

echo "$VBMETA_PATCHED_SHA256  $VBMETA_PATCHED" | sha256sum -c --quiet

# claude/uefi is the source of truth; mirror it into the Mu work tree.
rsync -a --delete --exclude=__pycache__ "$CLAUDE_ROOT/uefi/x1qPkg/" "$MU/Platforms/Samsung/x1qPkg/"
install -m 644 "$CLAUDE_ROOT/uefi/resources/x1q.toml" "$MU/Resources/Configs/x1q.toml"
install -m 644 "$CLAUDE_ROOT/uefi/resources/x1q-stock-fdt0.dtb" "$MU/Resources/DTBs/x1q.dtb"

mu_env
LOG="$REC/build.log"
( cd "$MU" && python3 build_uefi.py -d x1q -r "$MODE" ) >"$LOG" 2>&1 || {
  echo "UEFI build failed; see $LOG" >&2; tail -30 "$LOG" >&2; exit 1; }
grep -q "PROGRESS - Success" "$LOG"

FV="$MU/Build/x1qPkg/${MODE}_CLANGPDB/FV"
cp "$FV/SILICIUM_UEFI.fd" "$DEST/"
cp "$MU/Mu-x1q.img" "$DEST/"

# boot.img = Mu-x1q.img zero-padded to the boot partition size
# (same layout as legacy v31/v35 boot.img, checked 2026-11-20).
cp "$DEST/Mu-x1q.img" "$DEST/boot.img"
truncate -s "$BOOT_PART_SIZE" "$DEST/boot.img"
cp "$VBMETA_PATCHED" "$DEST/vbmeta.img"
tar -C "$DEST" --owner=0 --group=0 -cf "$DEST/$NAME.tar" boot.img vbmeta.img

# Keep only small text records in git; rewrite the build log to drop absolute noise.
( cd "$DEST" && sha256sum boot.img vbmeta.img SILICIUM_UEFI.fd Mu-x1q.img "$NAME.tar" ) | tee "$REC/SHA256SUMS"
( cd "$CLAUDE_ROOT" && git rev-parse --short HEAD 2>/dev/null || echo uncommitted ) > "$REC/source-commit"
( cd "$CLAUDE_ROOT" && git status --short uefi ) > "$REC/source-dirty"
gzip -9f "$LOG"
echo "OK: $DEST/$NAME.tar"
