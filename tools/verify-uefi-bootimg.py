#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static check of an x1q UEFI boot.img (Android boot image header v1).

usage: verify-uefi-bootimg.py BOOT_IMG [SILICIUM_UEFI.fd] [stock-fdt0.dtb]

Checks: magic, header version, kernel/second/dtb sizes, that the gzip kernel
payload ends with the given FD (BootShim + FD layout), that the appended DTB
equals the stock FDT0, and that the padding after the image is all zero.
"""
import gzip
import hashlib
import struct
import sys
import zlib


def sha(b):
    return hashlib.sha256(b).hexdigest()


def main():
    img = open(sys.argv[1], "rb").read()
    fd = open(sys.argv[2], "rb").read() if len(sys.argv) > 2 else None
    fdt = open(sys.argv[3], "rb").read() if len(sys.argv) > 3 else None
    ok = True

    assert img[:8] == b"ANDROID!", "bad magic"
    (kernel_size, kernel_addr, ramdisk_size, ramdisk_addr, second_size,
     second_addr, tags_addr, page_size, header_version, os_version) = struct.unpack_from("<10I", img, 8)
    print(f"header_version={header_version} page_size={page_size} kernel_size={kernel_size} "
          f"ramdisk_size={ramdisk_size} second_size={second_size}")
    if header_version != 1:
        print("WARN: header version is not 1")
        ok = False

    def align(n):
        return (n + page_size - 1) // page_size * page_size

    koff = page_size
    kernel = img[koff:koff + kernel_size]
    # Kernel = gzip(BootShim + FD) followed by appended DTB (legacy layout).
    d = zlib.decompressobj(16 + zlib.MAX_WBITS)
    raw = d.decompress(kernel)
    gz_len = kernel_size - len(d.unused_data)
    appended = d.unused_data
    print(f"gzip_payload={gz_len} raw={len(raw)} appended_dtb={len(appended)} sha={sha(appended)[:16]}")
    if fd is not None:
        if raw.endswith(fd):
            print(f"FD match: raw ends with SILICIUM_UEFI.fd (bootshim {len(raw) - len(fd)} bytes)")
        else:
            print("FAIL: FD not found at end of raw payload")
            ok = False
    if fdt is not None:
        if appended == fdt:
            print("FDT match: appended DTB == stock FDT0")
        else:
            print("FAIL: appended DTB differs from stock FDT0")
            ok = False

    end = koff + align(kernel_size) + align(ramdisk_size) + align(second_size)
    tail = img[end:]
    nz = len(tail) - tail.count(0)
    print(f"image_end={end} total={len(img)} nonzero_tail_bytes={nz}")
    if nz:
        print("WARN: non-zero data after image end")
        ok = False
    print("RESULT:", "OK" if ok else "CHECK")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
