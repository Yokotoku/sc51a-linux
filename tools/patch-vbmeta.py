#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the vbmeta.img with verification disabled from YOUR OWN stock vbmeta.img (do not redistribute the result).

usage: patch-vbmeta.py <stock vbmeta.img> <output>
Sets AvbVBMetaImageHeader.flags (big-endian u32 at offset 120) to 3 = HASHTREE_DISABLED | VERIFICATION_DISABLED.
Only useful with an unlocked bootloader. Nothing else is changed.
"""
import struct
import sys

src, dst = sys.argv[1:3]
d = bytearray(open(src, "rb").read())
if d[:4] != b"AVB0":
    sys.exit(f"{src}: not a vbmeta image")
old = struct.unpack_from(">I", d, 120)[0]
struct.pack_into(">I", d, 120, 3)
with open(dst, "xb") as f:
    f.write(d)
print(f"flags {old} -> 3, {len(d)} bytes")
