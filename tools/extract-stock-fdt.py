#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Extract the stock base device tree (uefi/resources/x1q-stock-fdt0.dtb) from YOUR OWN stock SC-51A boot.img.

usage: extract-stock-fdt.py <stock boot.img> <output>
The Samsung bootloader refuses a boot image without it. Do not redistribute the result.
"""
import hashlib
import struct
import sys

KNOWN = "b3aeb34a66528accde7ff21e1739224aa89a327595b99ea781bf4eb7b195b422"  # SC51AOMS1DWL1
src, dst = sys.argv[1:3]
d = open(src, "rb").read()
if d[:8] != b"ANDROID!":
    sys.exit(f"{src}: not an Android boot image")
i = 0
while (i := d.find(b"\xd0\x0d\xfe\xed", i)) >= 0:
    total, struct_off, strings_off, _, version = struct.unpack(">5I", d[i + 4:i + 24])
    if version == 17 and struct_off < total and strings_off < total and 0x10000 < total <= len(d) - i:
        break
    i += 4
else:
    sys.exit("no device tree found")
fdt = d[i:i + total]
h = hashlib.sha256(fdt).hexdigest()
if b"kona" not in fdt:
    sys.exit("the first device tree is not for SM8250 (kona): wrong boot.img?")
with open(dst, "xb") as f:
    f.write(fdt)
print(f"{len(fdt)} bytes at {i:#x}, sha256 {h}", "(same as the tested one)" if h == KNOWN else
      "\nWARNING: differs from the tested one (other firmware version or model): untested")
