# shellcheck shell=sh
# Common paths for SC-51A (x1q) builds. Source this file; do not execute.

CLAUDE_ROOT=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE:-$0}")/.." && pwd)

WORK="$CLAUDE_ROOT/work"
OUT="$CLAUDE_ROOT/out"
ARTIFACTS="$CLAUDE_ROOT/artifacts"
BUILDS="$CLAUDE_ROOT/builds"

MU="$WORK/Mu-Silicium"
KSRC="$WORK/linux-7.2.12"

# Optional unpacked tools (LLVM-19.1.7-Linux-X64/, nasm/, sysroot/). Not needed when they are installed system-wide.
TOOLCHAIN=${TOOLCHAIN:-$CLAUDE_ROOT/toolchain}

# Patched vbmeta (flags=3). Verified in-tree hash; same file used since v2.
VBMETA_PATCHED="$ARTIFACTS/baseline/vbmeta-patched.img"
VBMETA_PATCHED_SHA256=59098e10f158abcffea791c6ef097abbd3b1e474659c6910165ebef140f8a01d

BOOT_PART_SIZE=67108864        # boot partition: 64 MiB
RECOVERY_ESP_KIB=80756         # recovery partition FAT32 ESP size used since v30

mu_env() {
  export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
  [ -d "$TOOLCHAIN" ] || return 0
  export PATH="$TOOLCHAIN/sysroot/usr/bin:$TOOLCHAIN/LLVM-19.1.7-Linux-X64/bin:$TOOLCHAIN/nasm/bin:$PATH"
  export LD_LIBRARY_PATH="$TOOLCHAIN/lib:$TOOLCHAIN/sysroot/usr/lib:$TOOLCHAIN/sysroot/usr/lib/x86_64-linux-gnu"
  export CPATH="$TOOLCHAIN/sysroot/usr/include"
  export LIBRARY_PATH="$TOOLCHAIN/sysroot/usr/lib/x86_64-linux-gnu"
  export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
  export MONO_CFG_DIR="$TOOLCHAIN/sysroot/etc"
}

# LOCALVERSION must be *set* (even empty) so setlocalversion does not append
# "+" for this git tree; with CONFIG_LOCALVERSION_AUTO off the release is then
# exactly 7.2.12, matching /lib/modules/7.2.12 on the rootfs.
kmake() {
  LOCALVERSION= make -C "$KSRC" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- "$@"
}

check_name() {
  case "$1" in
    c[0-9][0-9]-*) ;;
    *) echo "build name must look like cNN-short-desc (e.g. c01-runtime-map)" >&2; exit 2 ;;
  esac
}
