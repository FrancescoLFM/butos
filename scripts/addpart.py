#!/usr/bin/env python3
"""Adds a partition to a disk image: addpart.py IMAGE NUMBER TYPE FILE

FILE goes after the end of the image and into entry NUMBER (1-4) of the
partition table, with that type (0x0c FAT32, 0x83 ext2).
"""
import os
import shutil
import struct
import sys

if len(sys.argv) != 5:
    sys.exit(__doc__)
image, number, kind, source = sys.argv[1], int(sys.argv[2]), int(sys.argv[3], 0), sys.argv[4]
with open(image, "r+b") as f, open(source, "rb") as part:
    start = (f.seek(0, os.SEEK_END) + 511) // 512
    f.seek(start * 512)
    shutil.copyfileobj(part, f, 1 << 20)
    sectors = (f.tell() + 511) // 512 - start
    f.truncate((start + sectors) * 512)
    f.seek(446 + 16 * (number - 1))
    f.write(struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", kind, b"\xfe\xff\xff", start, sectors))
