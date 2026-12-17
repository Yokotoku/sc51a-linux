#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import argparse
import math
import os
import struct

SECTOR = 512
DEFAULT_SIZE_KIB = 128 * 1024
DEFAULT_PART_START = 2048
SECTORS_PER_CLUSTER = 2
RESERVED_SECTORS = 32
NUM_FATS = 2
CLUSTER_SIZE = SECTOR * SECTORS_PER_CLUSTER


def fat_geometry(part_sectors):
    fat_sz = 1
    while True:
        data_sectors = part_sectors - RESERVED_SECTORS - NUM_FATS * fat_sz
        clusters = data_sectors // SECTORS_PER_CLUSTER
        needed = ((clusters + 2) * 4 + SECTOR - 1) // SECTOR
        if needed <= fat_sz:
            break
        fat_sz = needed
    data_start = RESERVED_SECTORS + NUM_FATS * fat_sz
    clusters = (part_sectors - data_start) // SECTORS_PER_CLUSTER
    return fat_sz, data_start, clusters


def name11(name):
    if "." in name:
        base, ext = name.split(".", 1)
    else:
        base, ext = name, ""
    base = base.upper()[:8].ljust(8)
    ext = ext.upper()[:3].ljust(3)
    return (base + ext).encode("ascii")


def dirent(name, attr, cluster=0, size=0):
    e = bytearray(32)
    e[0:11] = name11(name) if isinstance(name, str) else name
    e[11] = attr
    struct.pack_into("<H", e, 20, (cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", e, 26, cluster & 0xFFFF)
    struct.pack_into("<I", e, 28, size)
    return e


def dot_entries(self_cluster, parent_cluster):
    return [
        dirent(b".          ", 0x10, self_cluster),
        dirent(b"..         ", 0x10, parent_cluster),
    ]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--output", required=True)
    ap.add_argument("--boot-efi", required=True)
    ap.add_argument("--initrd")
    ap.add_argument("--dtb")
    ap.add_argument("--size-kib", type=int, default=DEFAULT_SIZE_KIB)
    ap.add_argument("--partitionless", action="store_true")
    ap.add_argument("--part-start", type=int, default=DEFAULT_PART_START)
    ap.add_argument("--root-file", action="append", default=[],
                    help="extra root-directory file as NAME=PATH (8.3 name), may repeat")
    args = ap.parse_args()

    total_sectors = args.size_kib * 1024 // SECTOR
    part_start = 0 if args.partitionless else args.part_start
    part_sectors = total_sectors if args.partitionless else total_sectors - part_start
    image_size = total_sectors * SECTOR
    if part_sectors <= 0:
        raise SystemExit("partition has no sectors")

    fat_sz, data_start, clusters = fat_geometry(part_sectors)
    assert clusters >= 65525, f"too few clusters for FAT32: {clusters}"
    assert (clusters + 2) * 4 <= fat_sz * SECTOR

    part_offset = part_start * SECTOR

    def cluster_offset(c):
        return part_offset + (data_start + (c - 2) * SECTORS_PER_CLUSTER) * SECTOR

    files = []
    next_cluster = 5

    boot = open(args.boot_efi, "rb").read()
    boot_cluster = next_cluster
    boot_clusters = math.ceil(len(boot) / CLUSTER_SIZE)
    next_cluster += boot_clusters
    files.append(("EFI/BOOT/BOOTAA64.EFI", boot_cluster, boot))

    initrd_cluster = 0
    if args.initrd:
        initrd = open(args.initrd, "rb").read()
        initrd_cluster = next_cluster
        next_cluster += math.ceil(len(initrd) / CLUSTER_SIZE)
        files.append(("INITRD.GZ", initrd_cluster, initrd))

    dtb_cluster = 0
    if args.dtb:
        dtb = open(args.dtb, "rb").read()
        dtb_cluster = next_cluster
        next_cluster += math.ceil(len(dtb) / CLUSTER_SIZE)
        files.append(("X1Q.DTB", dtb_cluster, dtb))

    extra = []
    for spec in args.root_file:
        name, path = spec.split("=", 1)
        data = open(path, "rb").read()
        start = next_cluster
        next_cluster += max(1, math.ceil(len(data) / CLUSTER_SIZE))
        files.append((name, start, data))
        extra.append((name, start, len(data)))

    used_clusters = next_cluster - 2
    free_clusters = clusters - used_clusters

    fat = [0] * (clusters + 2)
    fat[0] = 0x0FFFFFF8
    fat[1] = 0x0FFFFFFF
    for c in (2, 3, 4):
        fat[c] = 0x0FFFFFFF
    for _, start, data in files:
        n = math.ceil(len(data) / CLUSTER_SIZE)
        for i in range(n):
            fat[start + i] = 0x0FFFFFFF if i == n - 1 else start + i + 1

    with open(args.output, "wb") as f:
        f.truncate(image_size)

        if not args.partitionless:
            mbr = bytearray(SECTOR)
            e = 446
            mbr[e] = 0x80
            mbr[e + 1:e + 4] = b"\x00\x00\x00"
            mbr[e + 4] = 0x0C
            mbr[e + 5:e + 8] = b"\xFE\xFF\xFF"
            struct.pack_into("<I", mbr, e + 8, part_start)
            struct.pack_into("<I", mbr, e + 12, part_sectors)
            mbr[510:512] = b"\x55\xAA"
            f.seek(0)
            f.write(mbr)

        bs = bytearray(SECTOR)
        bs[0:3] = b"\xEB\x58\x90"
        bs[3:11] = b"MSWIN4.1"
        struct.pack_into("<H", bs, 11, SECTOR)
        bs[13] = SECTORS_PER_CLUSTER
        struct.pack_into("<H", bs, 14, RESERVED_SECTORS)
        bs[16] = NUM_FATS
        struct.pack_into("<H", bs, 17, 0)
        struct.pack_into("<H", bs, 19, 0)
        bs[21] = 0xF8
        struct.pack_into("<H", bs, 22, 0)
        struct.pack_into("<H", bs, 24, 32)
        struct.pack_into("<H", bs, 26, 64)
        struct.pack_into("<I", bs, 28, part_start)
        struct.pack_into("<I", bs, 32, part_sectors)
        struct.pack_into("<I", bs, 36, fat_sz)
        struct.pack_into("<H", bs, 40, 0)
        struct.pack_into("<H", bs, 42, 0)
        struct.pack_into("<I", bs, 44, 2)
        struct.pack_into("<H", bs, 48, 1)
        struct.pack_into("<H", bs, 50, 6)
        bs[64] = 0x80
        bs[66] = 0x29
        struct.pack_into("<I", bs, 67, 0x58315145)
        bs[71:82] = b"X1QESP     "
        bs[82:90] = b"FAT32   "
        bs[510:512] = b"\x55\xAA"

        fsinfo = bytearray(SECTOR)
        struct.pack_into("<I", fsinfo, 0, 0x41615252)
        struct.pack_into("<I", fsinfo, 484, 0x61417272)
        struct.pack_into("<I", fsinfo, 488, free_clusters)
        struct.pack_into("<I", fsinfo, 492, next_cluster)
        struct.pack_into("<I", fsinfo, 508, 0xAA550000)

        f.seek(part_offset)
        f.write(bs)
        f.seek(part_offset + SECTOR)
        f.write(fsinfo)
        f.seek(part_offset + 6 * SECTOR)
        f.write(bs)
        f.seek(part_offset + 7 * SECTOR)
        f.write(fsinfo)

        fat_bytes = bytearray(fat_sz * SECTOR)
        for i, v in enumerate(fat):
            struct.pack_into("<I", fat_bytes, i * 4, v)
        for n in range(NUM_FATS):
            f.seek(part_offset + (RESERVED_SECTORS + n * fat_sz) * SECTOR)
            f.write(fat_bytes)

        root = bytearray(CLUSTER_SIZE)
        entries = [dirent(b"X1QESP     ", 0x08), dirent("EFI", 0x10, 3)]
        if args.initrd:
            entries.append(dirent("INITRD.GZ", 0x20, initrd_cluster, len(open(args.initrd, "rb").read())))
        if args.dtb:
            entries.append(dirent("X1Q.DTB", 0x20, dtb_cluster, len(open(args.dtb, "rb").read())))
        for name, start, size in extra:
            entries.append(dirent(name, 0x20, start, size))
        assert len(entries) * 32 <= CLUSTER_SIZE
        for i, ent in enumerate(entries):
            root[i * 32:(i + 1) * 32] = ent
        f.seek(cluster_offset(2))
        f.write(root)

        efi = bytearray(CLUSTER_SIZE)
        entries = dot_entries(3, 0) + [dirent("BOOT", 0x10, 4)]
        for i, ent in enumerate(entries):
            efi[i * 32:(i + 1) * 32] = ent
        f.seek(cluster_offset(3))
        f.write(efi)

        bootdir = bytearray(CLUSTER_SIZE)
        entries = dot_entries(4, 3) + [dirent("BOOTAA64.EFI", 0x20, boot_cluster, len(boot))]
        for i, ent in enumerate(entries):
            bootdir[i * 32:(i + 1) * 32] = ent
        f.seek(cluster_offset(4))
        f.write(bootdir)

        for _, start, data in files:
            f.seek(cluster_offset(start))
            f.write(data)

    print(f"image={args.output}")
    print(f"size={image_size}")
    print(f"partitionless={args.partitionless}")
    print(f"partition_start={part_start} sectors={part_sectors}")
    print(f"fat_sz={fat_sz} clusters={clusters} used={used_clusters} free={free_clusters}")
    for path, start, data in files:
        print(f"file={path} cluster={start} size={len(data)}")


if __name__ == "__main__":
    main()
