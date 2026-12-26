#!/usr/bin/env python3
"""Writes owners and permission bits into a FAT32 image.

usage: fat_perms.py IMAGE SYSROOT TABLE      write them
       fat_perms.py -l IMAGE [OFFSET]        list what an image contains

FAT has no place for them: butos uses the creation time of the entries (the
format is described in src/fs/fat32/fat32.h). Files are 0755 if they are
executable in SYSROOT, the directory the image was filled with, else 0644;
directories are 0755; everything belongs to root. TABLE lists the exceptions:

    MODE USER GROUP PATH

with the names of SYSROOT/etc/passwd and SYSROOT/etc/group.
"""
import mmap
import os
import stat
import struct
import sys

META, NOBODY_DISK, NOBODY = 0xE0, 4095, 65534
ATTR_RO, ATTR_VOLUME, ATTR_DIR, ATTR_LFN = 0x01, 0x08, 0x10, 0x0F


class Fat32:
    def __init__(self, mem, offset=0):
        self.mem, self.base = mem, offset
        bpb = mem[offset:offset + 512]
        self.bps, self.spc, reserved, fats = struct.unpack_from("<HBHB", bpb, 11)
        fat_size, = struct.unpack_from("<I", bpb, 36)
        self.root, = struct.unpack_from("<I", bpb, 44)
        if bpb[510:512] != b"\x55\xaa" or self.bps != 512 or fat_size == 0:
            sys.exit("fat_perms: not a FAT32 partition")
        self.fat = offset + reserved * self.bps
        self.data = self.fat + fats * fat_size * self.bps

    def chain(self, cluster):
        """Offsets of the 32 byte slots of a directory."""
        while 2 <= cluster < 0x0FFFFFF8:
            start = self.data + (cluster - 2) * self.spc * self.bps
            yield from range(start, start + self.spc * self.bps, 32)
            cluster = struct.unpack_from("<I", self.mem, self.fat + cluster * 4)[0] & 0x0FFFFFFF

    def walk(self, cluster=None, path=""):
        """(path, offset of the short entry) of everything, directories first."""
        lfn = {}
        for off in self.chain(cluster or self.root):
            e = self.mem[off:off + 32]
            if e[0] == 0:
                return
            if e[0] == 0xE5:
                lfn = {}
                continue
            if e[11] == ATTR_LFN:
                if e[0] & 0x40:
                    lfn = {}
                lfn[e[0] & 0x1F] = e[1:11] + e[14:26] + e[28:32]
                continue
            if e[11] & ATTR_VOLUME or e[0:1] == b".":
                lfn = {}
                continue
            if lfn:
                name = b"".join(lfn[i] for i in sorted(lfn)).decode("utf-16-le").split("\0")[0]
            else:
                # Lower case short names are marked in byte 12
                base, ext = e[0:8].decode("latin-1").rstrip(), e[8:11].decode("latin-1").rstrip()
                base = base.lower() if e[12] & 0x08 else base
                ext = ext.lower() if e[12] & 0x10 else ext
                name = base + ("." + ext if ext else "")
            lfn = {}
            yield path + "/" + name, off
            if e[11] & ATTR_DIR:
                hi, lo = struct.unpack_from("<H", e, 20)[0], struct.unpack_from("<H", e, 26)[0]
                yield from self.walk(hi << 16 | lo, path + "/" + name)

    def set(self, off, mode, uid, gid):
        uid, gid = (NOBODY_DISK if i == NOBODY else i for i in (uid, gid))
        if uid > NOBODY_DISK or gid > NOBODY_DISK:
            sys.exit("fat_perms: ids go up to %d" % (NOBODY_DISK - 1))
        v = mode | uid << 12 | gid << 24
        self.mem[off + 13:off + 18] = bytes([META | v >> 32]) + struct.pack("<I", v & 0xFFFFFFFF)
        if not self.mem[off + 11] & ATTR_DIR:
            ro = 0 if mode & stat.S_IWUSR else ATTR_RO
            self.mem[off + 11] = self.mem[off + 11] & ~ATTR_RO | ro

    def get(self, off):
        tenth, low = self.mem[off + 13], struct.unpack_from("<I", self.mem, off + 14)[0]
        if tenth & 0xF0 != META:
            return None
        ids = (low >> 12 & 0xFFF, low >> 24 | (tenth & 0x0F) << 8)
        return (low & 0o7777,) + tuple(NOBODY if i == NOBODY_DISK else i for i in ids)


def names(path):
    with open(path) as f:
        rows = [line.rstrip("\n").split(":") for line in f if line.strip() and line[0] != "#"]
    return {r[0]: int(r[2]) for r in rows}


def read_table(path, users, groups):
    table = {}
    with open(path) as f:
        for n, line in enumerate(f, 1):
            words = line.split("#")[0].split()
            if not words:
                continue
            try:
                mode, user, group, name = words
                table[name] = (int(mode, 8), users[user], groups[group])
            except (ValueError, KeyError) as e:
                sys.exit("%s:%d: %s: %s" % (path, n, type(e).__name__, e))
    return table


def main(argv):
    if len(argv) >= 3 and argv[1] == "-l":
        with open(argv[2], "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as mem:
            fs = Fat32(mem, int(argv[3]) if len(argv) > 3 else 0)
            for path, off in fs.walk():
                m = fs.get(off)
                print("%04o %5d %5d %s" % (m + (path,)) if m else "   -     -     - " + path)
        return
    if len(argv) != 4:
        sys.exit(__doc__)
    image, sysroot, table = argv[1:]
    table = read_table(table, names(sysroot + "/etc/passwd"), names(sysroot + "/etc/group"))
    with open(image, "r+b") as f, mmap.mmap(f.fileno(), 0) as mem:
        fs = Fat32(mem)
        for path, off in fs.walk():
            host = os.stat(sysroot + path)
            mode = 0o755 if stat.S_ISDIR(host.st_mode) or host.st_mode & 0o100 else 0o644
            fs.set(off, *table.pop(path, (mode, 0, 0)))
    if table:
        sys.exit("fat_perms: not in the image: " + " ".join(table))


main(sys.argv)
