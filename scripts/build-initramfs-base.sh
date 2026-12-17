#!/bin/bash
# SPDX-License-Identifier: MIT
# Build the initramfs base (static busybox, e2fsck, dropbear, i2c helpers) from Alpine packages. PC only.
#   usage: scripts/build-initramfs-base.sh <authorized_keys> [--update-lock]
# Output: artifacts/initramfs-base/s1-base-INITRD.GZ + add/sbin/*, with SHA256 lines in artifacts/MANIFEST.sha256 (both
# used by build-recovery.sh). Packages are pinned in initramfs/apks.lock (name version sha256); --update-lock takes
# the current versions of the Alpine branch instead. No SSH host key is put in: the init makes one at each rescue boot.
# The result contains YOUR public key: do not distribute images built with it.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd); KEYS=${1:?authorized_keys file}; UPD=${2:-}
R=https://dl-cdn.alpinelinux.org/alpine/v3.24/main/aarch64; LOCK=$ROOT/initramfs/apks.lock
PKGS="busybox-static musl e2fsprogs e2fsprogs-libs libblkid libuuid libcom_err libeconf dropbear skalibs-libs utmps-libs zlib"
OUT=${OUT_DIR:-$ROOT/artifacts}; D=$OUT/initramfs-base; [ -e "$D" ] && { echo "$D exists" >&2; exit 1; }
grep -qE '^(ssh-|ecdsa-|sk-)' "$KEYS" || { echo "$KEYS: no public key" >&2; exit 1; }
CC=${CROSS_COMPILE:-aarch64-linux-gnu-}gcc
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/apk" "$T/x" "$T/r"
if [ "$UPD" = --update-lock ]; then
  curl -fsS "$R/APKINDEX.tar.gz" | tar -xzO APKINDEX 2>/dev/null |
    awk 'BEGIN{RS="";FS="\n"}{p=v="";for(i=1;i<=NF;i++){if($i~/^P:/)p=substr($i,3);if($i~/^V:/)v=substr($i,3)}print p,v}' > "$T/index"
  for p in $PKGS; do v=$(awk -v p="$p" '$1==p{print $2}' "$T/index"); curl -fsS -o "$T/apk/$p" "$R/$p-$v.apk"
    echo "$p $v $(sha256sum "$T/apk/$p" | cut -d' ' -f1)"; done > "$LOCK.new"; mv "$LOCK.new" "$LOCK"
fi
while read -r p v h; do
  [ -f "$T/apk/$p" ] || curl -fsS -o "$T/apk/$p" "$R/$p-$v.apk" || { echo "$p-$v is gone from the mirror: --update-lock" >&2; exit 1; }
  echo "$h  $T/apk/$p" | sha256sum -c --quiet
  tar -C "$T/x" -xzf "$T/apk/$p" --warning=no-unknown-keyword 2>/dev/null
done < "$LOCK"
X=$T/x; I=$T/r
mkdir -p "$I"/{bin,sbin,lib,etc/dropbear,root/.ssh,usr/lib,usr/sbin,usr/bin,proc,sys,dev,tmp,run,mnt}
install -m 755 "$X/bin/busybox.static" "$I/bin/busybox"
for a in dmesg grep hexdump ip ls mkdir mount sh sleep; do ln -s busybox "$I/bin/$a"; done
install -m 755 "$(find "$X" -name e2fsck -type f)" "$I/sbin/e2fsck"
install -m 755 "$(find "$X" -name dropbear -type f -path '*sbin*')" "$I/usr/sbin/dropbear"
install -m 755 "$(find "$X" -name dropbearkey -type f)" "$I/usr/bin/dropbearkey"
for n in ld-musl-aarch64.so.1 libc.musl-aarch64.so.1 libblkid.so.1 libcom_err.so.2 libe2p.so.2 libext2fs.so.2 libuuid.so.1 \
         libeconf.so.0 libskarnet.so.2 libutmps.so.0 libz.so.1; do
  f=$(find "$X" \( -name "$n" -o -name "$n.*" \) | head -20); [ -n "$f" ] || { echo "library $n not found" >&2; exit 1; }
  for l in $f; do case $l in */usr/lib/*) d=usr/lib;; *) d=lib;; esac; cp -a "$l" "$I/$d/"; done
done
install -m 600 "$KEYS" "$I/etc/dropbear/authorized_keys"; install -m 600 "$KEYS" "$I/root/.ssh/authorized_keys"
echo 'root:x:0:0:root:/root:/bin/sh' > "$I/etc/passwd"; echo 'root:x:0:' > "$I/etc/group"
(umask 077; echo 'root:*:20000:0:99999:7:::' > "$I/etc/shadow"); echo /bin/sh > "$I/etc/shells"
echo sc51a > "$I/etc/hostname"; echo '127.0.0.1 localhost sc51a' > "$I/etc/hosts"
# every NEEDED library must be there
for b in sbin/e2fsck usr/sbin/dropbear usr/bin/dropbearkey $(cd "$I" && find lib usr/lib -type f ! -name 'ld-musl*'); do
  for n in $(${CC%gcc}readelf -d "$I/$b" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p'); do
    [ -e "$I/lib/$n" ] || [ -e "$I/usr/lib/$n" ] || { echo "$b needs $n" >&2; exit 1; }; done; done
mkdir -p "$D/add/sbin"
(cd "$I" && find . -print0 | LC_ALL=C sort -z | cpio --null -o -H newc --owner=0:0 --quiet | gzip -9 -n) > "$D/s1-base-INITRD.GZ"
for t in i2c-dump i2c-cmd; do "$CC" -static -O2 -Wall -s -o "$D/add/sbin/$t" "$ROOT/tools/i2c/$t.c"; done
touch "$OUT/MANIFEST.sha256"; sed -i '\# ./initramfs-base/#d' "$OUT/MANIFEST.sha256"
(cd "$OUT" && find ./initramfs-base -type f | LC_ALL=C sort | xargs sha256sum) >> "$OUT/MANIFEST.sha256"
echo "OK: $D"
