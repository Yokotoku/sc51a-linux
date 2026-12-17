#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Minimal FAT32 reader to verify recovery ESP images (no mtools needed).

usage: read_fat32_esp.py IMAGE [--partitionless] [--extract DIR]

Lists every file (8.3 names, recursive) with size and SHA256, following the
FAT cluster chains. Exits non-zero on obvious structural problems.
"""
import argparse
import hashlib
import os
import struct
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--part-start", type=int, default=0, help="partition start sector (0 = partitionless)")
    ap.add_argument("--extract")
    a = ap.parse_args()

    img = open(a.image, "rb").read()
    base = a.part_start * 512
    bs = img[base:base + 512]
    if bs[510:512] != b"\x55\xAA" or bs[82:90] != b"FAT32   ":
        sys.exit("not a FAT32 boot sector")
    bps, spc = struct.unpack_from("<HB", bs, 11)
    rsvd, nfats = struct.unpack_from("<HB", bs, 14)
    fatsz = struct.unpack_from("<I", bs, 36)[0]
    root_clu = struct.unpack_from("<I", bs, 44)[0]
    fat_off = base + rsvd * bps
    data_off = base + (rsvd + nfats * fatsz) * bps
    csize = bps * spc

    def fat(c):
        return struct.unpack_from("<I", img, fat_off + c * 4)[0] & 0x0FFFFFFF

    def chain(c):
        seen = set()
        while 2 <= c < 0x0FFFFFF8:
            if c in seen:
                sys.exit(f"FAT loop at cluster {c}")
            seen.add(c)
            yield c
            c = fat(c)

    def read_chain(c, size=None):
        out = b"".join(img[data_off + (x - 2) * csize: data_off + (x - 1) * csize] for x in chain(c))
        return out if size is None else out[:size]

    def walk(clu, prefix):
        d = read_chain(clu)
        for i in range(0, len(d), 32):
            e = d[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] == 0x0F or e[11] & 0x08:
                continue
            name = e[0:8].decode().rstrip()
            ext = e[8:11].decode().rstrip()
            full = name + ("." + ext if ext else "")
            if full in (".", ".."):
                continue
            c = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
            size = struct.unpack_from("<I", e, 28)[0]
            path = prefix + full
            if e[11] & 0x10:
                print(f"{'<DIR>':>10}  {path}/")
                walk(c, path + "/")
            else:
                data = read_chain(c, size)
                if len(data) != size:
                    sys.exit(f"short chain for {path}")
                print(f"{size:>10}  {hashlib.sha256(data).hexdigest()}  {path}")
                if a.extract:
                    dst = os.path.join(a.extract, path)
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    open(dst, "wb").write(data)

    walk(root_clu, "/")


if __name__ == "__main__":
    main()
