#!/bin/bash
# SPDX-License-Identifier: MIT
# Get the pinned upstream sources and apply this repository's patches (PC only, never touches a device).
#   usage: scripts/fetch-sources.sh [uefi|kernel|all] [destination, default: work/]
# uefi  : Mu-Silicium + submodules at the commits of uefi/patches/BASE-COMMITS.txt, our patches, and the Qualcomm UEFI
#         drivers for x1q = upstream's own Binaries/r8q (S20 FE, same SM8250 boot firmware family; byte-identical).
# kernel: linux-7.2.12 from kernel.org (SHA256 checked), as a git tree with kernel/patches applied, config installed.
# An existing destination is never overwritten.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); WHAT=${1:-all}; DST=${2:-$ROOT/work}
KV=7.2.12; KCONF=${KCONF:-$ROOT/kernel/config}
mkdir -p "$DST"; DST=$(cd "$DST" && pwd)
BASECORE_SUBS="BaseTools/Source/C/BrotliCompress/brotli MdeModulePkg/Library/BrotliCustomDecompressLib/brotli
 MdeModulePkg/Universal/RegularExpressionDxe/oniguruma MdePkg/Library/BaseFdtLib/libfdt
 MdePkg/Library/MipiSysTLib/mipisyst SecurityPkg/DeviceSecurity/SpdmLib/libspdm"
pin() { awk -v p="$1" '$2==p{print $1}' "$ROOT/uefi/patches/BASE-COMMITS.txt"; }
get() { # url sha dir
  [ -n "$2" ] || { echo "no pinned commit for $3" >&2; exit 1; }
  mkdir -p "$3"; git -C "$3" init -q; git -C "$3" remote add origin "$1" 2>/dev/null || git -C "$3" remote set-url origin "$1"
  git -C "$3" fetch -q --depth 1 origin "$2"; git -C "$3" checkout -q -f FETCH_HEAD
  [ "$(git -C "$3" rev-parse HEAD)" = "$2" ] || { echo "$3 is not at $2" >&2; exit 1; }
  echo "  $3 @ ${2:0:12}"
}
fetch_uefi() {
  M=$DST/Mu-Silicium; [ -e "$M" ] && { echo "$M exists" >&2; exit 1; }
  get https://github.com/Project-Silicium/Mu-Silicium.git "$(head -1 "$ROOT/uefi/patches/BASE-COMMITS.txt" | tr -d ' ')" "$M"
  git -C "$M" config -f .gitmodules --get-regexp '^submodule\..*\.path$' | while read -r key path; do
    get "$(git -C "$M" config -f .gitmodules "${key%.path}.url")" "$(pin "$path")" "$M/$path" </dev/null
  done
  for path in $BASECORE_SUBS; do git -C "$M/Mu_Basecore" submodule --quiet update --init --depth 1 "$path" </dev/null; done
  # register the checkouts as the superproject's submodules, or build tools would fetch them again
  git -C "$M" submodule init -q
  git -C "$M"               apply --whitespace=nowarn "$ROOT/uefi/patches/0001-mu-silicium-SiliciumPkg.patch"
  git -C "$M/Mu_Basecore"   apply --whitespace=nowarn "$ROOT/uefi/patches/0002-mu-basecore.patch"
  git -C "$M/Common/Mu"     apply --whitespace=nowarn "$ROOT/uefi/patches/0003-common-mu.patch"
  git -C "$M"               apply --whitespace=nowarn "$ROOT/uefi/patches/0004-konapkg-watchdog-30s.patch"
  cp -a "$M/Binaries/r8q" "$M/Binaries/x1q"
  echo "OK: $M"
}
fetch_kernel() {
  K=$DST/linux-$KV; [ -e "$K" ] && { echo "$K exists" >&2; exit 1; }
  T=$DST/linux-$KV.tar.xz
  B=https://cdn.kernel.org/pub/linux/kernel/v7.x
  [ -f "$T" ] || curl -fsSL -o "$T" "$B/linux-$KV.tar.xz"
  want=$(curl -fsSL "$B/sha256sums.asc" | awk -v f="linux-$KV.tar.xz" '$2==f{print $1}')
  [ -n "$want" ] && echo "$want  $T" | sha256sum -c --quiet || { echo "kernel tarball checksum mismatch" >&2; exit 1; }
  tar -C "$DST" -xf "$T"
  git -C "$K" init -q; git -C "$K" add -Af; git -C "$K" -c user.name=build -c user.email=build@localhost commit -qm "linux-$KV"
  git -C "$K" -c user.name=build -c user.email=build@localhost am -q --whitespace=nowarn "$ROOT"/kernel/patches/*.patch
  [ -f "$KCONF" ] && cp "$KCONF" "$K/.config"
  echo "OK: $K ($(ls "$ROOT"/kernel/patches/*.patch | wc -l) patches)"
}
case $WHAT in uefi) fetch_uefi;; kernel) fetch_kernel;; all) fetch_uefi; fetch_kernel;; *) echo "uefi|kernel|all" >&2; exit 2;; esac
