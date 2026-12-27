#!/usr/bin/env python3
"""Makes the ext2 root filesystem of butos, without mounting anything or being root.

usage: mkext2.py [-s MB] [-t TABLE] [-p N] IMAGE SECTOR TREE[=PATH]...
       mkext2.py -l IMAGE SECTOR            lists what a filesystem contains
       mkext2.py -c PATH IMAGE SECTOR       writes a file of it on the standard output

The filesystem starts at SECTOR (512 bytes) of IMAGE and takes MB megabytes: what
the image had from there on is lost. Each TREE, a directory or a file of this
machine, is copied to PATH of the new filesystem (/), over what the previous ones
put there; symbolic links stay links. -p N also records it as partition N of the
partition table.

Everything belongs to root; files are 0755 if they are executable, else 0644,
directories 0755. TABLE lists the exceptions:

    MODE USER GROUP PATH

with the names of /etc/passwd and /etc/group of the filesystem.

The format is that of "mke2fs -t ext2 -b 4096 -I 128": rev 1, filetype, sparse_super,
large_file. Unused blocks are never written, so the image is a sparse file.
"""
import getopt
import os
import stat
import struct
import sys
import time
import uuid

BLOCK = 4096
PER_GROUP = BLOCK * 8
INODE_SIZE = 128
PTRS = BLOCK // 4
FIRST_INO = 11
ROOT_INO = 2
FT = {stat.S_IFREG: 1, stat.S_IFDIR: 2, stat.S_IFLNK: 7}
TYPES = {1: "-", 2: "d", 3: "c", 4: "b", 5: "p", 6: "s", 7: "l"}


def die(*words):
    sys.exit("mkext2: " + " ".join(str(w) for w in words))


class Node:
    def __init__(self, kind, mode, mtime, source=None, target=None):
        self.kind, self.mode, self.mtime = kind, mode, mtime
        self.uid = self.gid = 0
        self.source, self.target = source, target
        self.entries = {} if kind == stat.S_IFDIR else None
        self.ino = 0


def read_tree(root, host, path):
    """Copies a file or directory of this machine to path, under root"""
    st = os.lstat(host)
    parts = [p for p in path.split("/") if p]
    if stat.S_ISLNK(st.st_mode):
        node = Node(stat.S_IFLNK, 0o777, int(st.st_mtime), target=os.fsencode(os.readlink(host)))
    elif stat.S_ISDIR(st.st_mode):
        node = Node(stat.S_IFDIR, 0o755, int(st.st_mtime))
    elif stat.S_ISREG(st.st_mode):
        node = Node(stat.S_IFREG, 0o755 if st.st_mode & 0o100 else 0o644, int(st.st_mtime), source=host)
    else:
        die("what is", host)
    if parts:
        dir = root
        for p in parts[:-1]:
            dir = dir.entries.setdefault(p, Node(stat.S_IFDIR, 0o755, int(time.time())))
            if dir.entries is None:
                die(path + ": not below a directory")
        old = dir.entries.get(parts[-1])
        if old and old.kind == node.kind == stat.S_IFDIR:
            node = old
        else:
            dir.entries[parts[-1]] = node
    else:
        node = root
    if stat.S_ISDIR(st.st_mode):
        for name in sorted(os.listdir(host)):
            if name != ".DS_Store":
                read_tree(root, os.path.join(host, name), path + "/" + name)


def find(root, path):
    node = root
    for p in path.split("/"):
        if p:
            node = node.entries.get(p) if node.entries is not None else None
            if node is None:
                return None
    return node


def set_owners(root, table):
    def ids(path):
        node = find(root, path)
        if node is None or node.source is None:
            die("no", path, "in the filesystem")
        with open(node.source) as f:
            rows = [line.rstrip("\n").split(":") for line in f if line.strip() and line[0] != "#"]
        return {r[0]: int(r[2]) for r in rows}

    users, groups = ids("/etc/passwd"), ids("/etc/group")
    with open(table) as f:
        for n, line in enumerate(f, 1):
            words = line.split("#")[0].split()
            if not words:
                continue
            try:
                mode, user, group, path = words
                mode, uid, gid = int(mode, 8), users[user], groups[group]
            except (ValueError, KeyError) as e:
                die("%s:%d: %s: %s" % (table, n, type(e).__name__, e))
            optional = path.startswith("?")
            node = find(root, path.lstrip("?"))
            if node is None:
                if optional:
                    continue
                die("%s:%d: there is no %s" % (table, n, path))
            node.mode, node.uid, node.gid = mode, uid, gid


def has_super(group):
    """sparse_super: copies of the superblock in groups 0, 1 and the powers of 3, 5 and 7"""
    if group < 2:
        return True
    for base in (3, 5, 7):
        n = base
        while n < group:
            n *= base
        if n == group:
            return True
    return False


class Writer:
    def __init__(self, f, start, megabytes):
        self.f, self.start = f, start
        self.blocks = megabytes * 1048576 // BLOCK
        self.groups = (self.blocks + PER_GROUP - 1) // PER_GROUP
        # One inode every 16 KiB, in whole blocks of the table
        per_block = BLOCK // INODE_SIZE
        self.inodes_per_group = min(PER_GROUP, max(per_block, self.blocks // 4 // self.groups // per_block * per_block))
        self.itable_blocks = self.inodes_per_group // per_block
        self.gdt_blocks = (self.groups * 32 + BLOCK - 1) // BLOCK
        self.bitmaps = [bytearray(BLOCK) for _ in range(self.groups)]
        self.used_dirs = [0] * self.groups
        self.next_block, self.next_ino = 0, FIRST_INO
        self.inodes = {}
        self.meta = []
        for g in range(self.groups):
            at = first = g * PER_GROUP
            if has_super(g):
                at += 1 + self.gdt_blocks
            self.meta.append(at)
            at += 2 + self.itable_blocks
            if at >= self.blocks:
                die("the last block group is too small, choose another size")
            for b in range(first, at):
                self.mark(b)
        # What the last bitmap has beyond the end doesn't exist
        for b in range(self.blocks, self.groups * PER_GROUP):
            self.mark(b)

    def mark(self, block):
        self.bitmaps[block // PER_GROUP][block % PER_GROUP // 8] |= 1 << block % 8

    def write(self, block, data):
        self.f.seek(self.start + block * BLOCK)
        self.f.write(data)

    def alloc(self):
        while self.next_block < self.blocks:
            b = self.next_block
            self.next_block += 1
            if not self.bitmaps[b // PER_GROUP][b % PER_GROUP // 8] >> b % 8 & 1:
                self.mark(b)
                return b
        die("the files don't fit, make the filesystem larger")

    def new_ino(self):
        ino = self.next_ino
        self.next_ino += 1
        if ino > self.groups * self.inodes_per_group:
            die("too many files, make the filesystem larger")
        return ino

    def put_data(self, data):
        """Writes the contents of a file: the 15 pointers of the inode, how many blocks it takes"""
        used = 0

        def tree(blocks, depth):
            """Block with the pointers to blocks, through depth more levels"""
            nonlocal used
            me = self.alloc()
            used += 1
            if depth:
                span = PTRS ** depth
                blocks = [tree(blocks[i:i + span], depth - 1) for i in range(0, len(blocks), span)]
            self.write(me, struct.pack("<%dI" % len(blocks), *blocks).ljust(BLOCK, b"\0"))
            return me

        n = (len(data) + BLOCK - 1) // BLOCK
        blocks = [self.alloc() for _ in range(n)]
        used += n
        # Runs of consecutive blocks in one go
        i = 0
        while i < n:
            j = i + 1
            while j < n and blocks[j] == blocks[j - 1] + 1:
                j += 1
            self.write(blocks[i], data[i * BLOCK:j * BLOCK].ljust((j - i) * BLOCK, b"\0"))
            i = j
        ptrs, rest = blocks[:12], blocks[12:]
        ptrs += [0] * (12 - len(ptrs))
        for depth in range(3):
            span = PTRS ** (depth + 1)
            ptrs.append(tree(rest[:span], depth) if rest else 0)
            rest = rest[span:]
        return ptrs, used

    def put_inode(self, node, links, size, ptrs, used):
        t = node.mtime
        self.inodes[node.ino] = struct.pack(
            "<HHIIIIIHHII", node.kind | node.mode, node.uid & 0xFFFF, size, t, t, t, 0, node.gid & 0xFFFF,
            links, used * (BLOCK // 512), 0) + struct.pack("<I", 0) + ptrs + struct.pack(
            "<IIII", 0, 0, 0, 0) + struct.pack("<BBHHHI", 0, 0, 0, node.uid >> 16, node.gid >> 16, 0)

    def put_dir(self, node, parent):
        for child in node.entries.values():
            child.ino = self.new_ino()
        self.used_dirs[(node.ino - 1) // self.inodes_per_group] += 1
        entries = [(b".", node.ino, 2), (b"..", parent.ino, 2)]
        entries += [(os.fsencode(n), c.ino, FT[c.kind]) for n, c in sorted(node.entries.items())]
        out, block = bytearray(), bytearray()
        last = 0
        for name, ino, kind in entries:
            if len(name) > 255:
                die("name too long:", name)
            size = (8 + len(name) + 3) & ~3
            if len(block) + size > BLOCK:
                struct.pack_into("<H", block, last + 4, BLOCK - last)
                out += block.ljust(BLOCK, b"\0")
                block = bytearray()
            last = len(block)
            block += (struct.pack("<IHBB", ino, size, len(name), kind) + name).ljust(size, b"\0")
        struct.pack_into("<H", block, last + 4, BLOCK - last)
        out += block.ljust(BLOCK, b"\0")
        if node.ino == FIRST_INO:
            # lost+found has room from the start, when it is needed there may be none left
            for _ in range(3):
                out += struct.pack("<IHBB", 0, BLOCK, 0, 0).ljust(BLOCK, b"\0")
        ptrs, used = self.put_data(out)
        links = 2 + sum(c.kind == stat.S_IFDIR for c in node.entries.values())
        self.put_inode(node, links, len(out), struct.pack("<15I", *ptrs), used)
        for child in node.entries.values():
            self.put_node(child, node)

    def put_node(self, node, parent):
        if node.kind == stat.S_IFDIR:
            self.put_dir(node, parent)
        elif node.kind == stat.S_IFLNK and len(node.target) < 60:
            # In the place of the pointers
            self.put_inode(node, 1, len(node.target), node.target.ljust(60, b"\0"), 0)
        else:
            data = node.target
            if data is None:
                with open(node.source, "rb") as f:
                    data = f.read()
            ptrs, used = self.put_data(data)
            self.put_inode(node, 1, len(data), struct.pack("<15I", *ptrs), used)

    def finish(self):
        """Tables, bitmaps and superblocks"""
        ipg = self.inodes_per_group
        gdt, free_blocks, free_inodes = b"", 0, 0
        for g in range(self.groups):
            at = self.meta[g]
            blocks = sum(8 - bin(byte).count("1") for byte in self.bitmaps[g])
            used = [i for i in range(ipg) if g * ipg + i + 1 in self.inodes or g * ipg + i + 1 < FIRST_INO]
            bitmap = bytearray(BLOCK)
            for i in list(used) + list(range(ipg, BLOCK * 8)):
                bitmap[i // 8] |= 1 << i % 8
            table = b"".join(self.inodes.get(g * ipg + i + 1, b"").ljust(INODE_SIZE, b"\0")
                             for i in range(max(used) + 1 if used else 0))
            self.write(at, self.bitmaps[g])
            self.write(at + 1, bitmap)
            self.write(at + 2, table)
            gdt += struct.pack("<IIIHHHH12x", at, at + 1, at + 2, blocks, ipg - len(used), self.used_dirs[g], 0)
            free_blocks += blocks
            free_inodes += ipg - len(used)
        now = int(time.time())
        ident = uuid.uuid4().bytes
        for g in reversed(range(self.groups)):
            if not has_super(g):
                continue
            sb = struct.pack("<13IHHHHHHIIIIHHIHHIII", self.groups * ipg, self.blocks, 0, free_blocks, free_inodes,
                             0, 2, 2, PER_GROUP, PER_GROUP, ipg, 0, now,
                             0, 0xFFFF, 0xEF53, 1, 1, 0, now, 0, 0, 1, 0, 0,
                             FIRST_INO, INODE_SIZE, g, 0, 2, 3) + ident + b"butos".ljust(16, b"\0")
            sb = sb.ljust(1024, b"\0")
            self.write(g * PER_GROUP, b"\0" * 1024 + sb if g == 0 else sb)
            self.write(g * PER_GROUP + 1, gdt)


class Reader:
    def __init__(self, f, start):
        self.f, self.start = f, start
        f.seek(start + 1024)
        sb = f.read(1024)
        if len(sb) < 1024 or sb[56:58] != b"\x53\xef":
            die("there is no ext2 there")
        self.block = 1024 << struct.unpack_from("<I", sb, 24)[0]
        self.ipg, = struct.unpack_from("<I", sb, 40)
        self.inode_size, = struct.unpack_from("<H", sb, 88)
        self.gdt = self.read((1024 // self.block + 1) * self.block, 32 * 4096)

    def read(self, at, n):
        self.f.seek(self.start + at)
        return self.f.read(n)

    def inode(self, ino):
        table, = struct.unpack_from("<I", self.gdt, (ino - 1) // self.ipg * 32 + 8)
        raw = self.read(table * self.block + (ino - 1) % self.ipg * self.inode_size, 128)
        mode, uid, size, _, _, mtime, _, gid, links = struct.unpack_from("<HHIIIIIHH", raw)
        return mode, uid, gid, size, links, mtime, raw[40:100]

    def data(self, ino):
        mode, _, _, size, _, _, ptrs = self.inode(ino)
        if stat.S_ISLNK(mode) and size < 60:
            return ptrs[:size]
        out = bytearray()

        def walk(block, depth):
            if len(out) >= size:
                return
            if depth and block:
                for b in struct.unpack("<%dI" % (self.block // 4), self.read(block * self.block, self.block)):
                    walk(b, depth - 1)
            else:
                n = self.block * (self.block // 4) ** depth
                out.extend(self.read(block * self.block, n) if block else bytes(min(n, size - len(out))))

        for i, b in enumerate(struct.unpack("<15I", ptrs)):
            walk(b, max(0, i - 11))
        return bytes(out[:size])

    def entries(self, ino):
        data, at = self.data(ino), 0
        while at < len(data):
            child, size, n, kind = struct.unpack_from("<IHBB", data, at)
            name = data[at + 8:at + 8 + n]
            if child and name not in (b".", b".."):
                yield os.fsdecode(name), child, kind
            at += size

    def list(self, ino=ROOT_INO, path=""):
        for name, child, kind in sorted(self.entries(ino)):
            mode, uid, gid, size, links, mtime, _ = self.inode(child)
            print("%6d %s%04o %2d %5d %5d %9d %s %s/%s%s" % (
                child, TYPES.get(kind, "?"), mode & 0o7777, links, uid, gid, size,
                time.strftime("%Y-%m-%d %H:%M", time.localtime(mtime)), path, name,
                " -> " + os.fsdecode(self.data(child)) if kind == 7 else ""))
            if kind == 2:
                self.list(child, path + "/" + name)

    def lookup(self, path):
        ino = ROOT_INO
        for p in path.split("/"):
            if p:
                ino = next((c for n, c, _ in self.entries(ino) if n == p), None) or die("no", path)
        return ino


def set_partition(f, number, first, sectors):
    at = 446 + 16 * (number - 1)
    f.seek(at)
    f.write(struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", 0x83, b"\xfe\xff\xff", first, sectors))


def main(argv):
    opts, args = getopt.gnu_getopt(argv[1:], "s:t:p:lc:")
    opts = dict(opts)
    if len(args) < 2:
        sys.exit(__doc__)
    image, sector = args[0], int(args[1])
    if "-l" in opts or "-c" in opts:
        with open(image, "rb") as f:
            fs = Reader(f, sector * 512)
            if "-l" in opts:
                fs.list()
            else:
                sys.stdout.buffer.write(fs.data(fs.lookup(opts["-c"])))
        return
    megabytes = int(opts.get("-s", 512))
    root = Node(stat.S_IFDIR, 0o755, int(time.time()))
    root.ino = ROOT_INO
    for arg in args[2:]:
        host, _, path = arg.partition("=")
        read_tree(root, host, path)
    if "-t" in opts:
        set_owners(root, opts["-t"])
    lost = root.entries["lost+found"] = Node(stat.S_IFDIR, 0o700, int(time.time()))
    # It is always the first inode
    rest = {n: c for n, c in root.entries.items() if c is not lost}
    root.entries = {"lost+found": lost, **rest}
    with open(image, "r+b" if os.path.exists(image) else "w+b") as f:
        f.truncate(sector * 512)
        f.truncate(sector * 512 + megabytes * 1048576)
        fs = Writer(f, sector * 512, megabytes)
        fs.put_dir(root, root)
        fs.finish()
        if "-p" in opts:
            set_partition(f, int(opts["-p"]), sector, megabytes * 2048)


if __name__ == "__main__":
    main(sys.argv)
