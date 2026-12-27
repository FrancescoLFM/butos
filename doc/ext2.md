# The ext2 root filesystem

The root is an ext2 filesystem on the second partition of the disk (`hda2`; `hda1` is the
boot loader). `make` creates it with `scripts/mkext2.py`, 512 MiB by default
(`make ROOT_MB=1024`; the image is a sparse file). Linux can mount it, macOS can't.
The script also reads it; 535 is the sector where it starts, printed by `make`
(`ROOT_LBA`: it depends on the size of the kernel).

    python3 scripts/mkext2.py -l qemu/vhdd.img 535            # lists every file, with owners
    python3 scripts/mkext2.py -c /etc/passwd qemu/vhdd.img 535    # prints one

**`make` writes the whole image again**: what was saved inside butos is lost. A machine that
is running goes on with the old image, which disappears with it.

Files are root's, 0755 if executable on the host, else 0644, with the exceptions of
`scripts/perms.table`. Symbolic links of `build/sysroot/` stay links.

## The driver (`src/fs/ext2/`)

* Revisions 0 and 1, blocks of 1, 2 and 4 KiB, features `filetype`, `sparse_super` and
  `large_file`. With other incompatible features (ext3 journal to replay, ext4 extents) it
  doesn't mount; with other read-only ones it only mounts with `-o ro`.
* Hard and symbolic links, sparse files, sockets and other special files, ids of 32 bits.
  Files up to 2 GiB. No extended attributes, no indexed directories.
* `ext2.c` mount and vnode operations, `inode.c` inodes and block maps, `dir.c` directories,
  `alloc.c` bitmaps. Blocks go through a write-back cache (`fs/bcache.c`), a sixteenth of
  the memory but no more than 64 MiB.
* Metadata operations and the close of a written file sync the cache. An open file that was
  deleted is in the list of orphans of the superblock, as in ext3: if the machine stops, the
  next mount frees it.

There is no journal and no `fsck` inside butos. After a power cut in the middle of a write
there may be lost blocks or a wrong count; the kernel says "it wasn't unmounted cleanly" and
mounts it anyway. To repair the image, with butos off:

    ports/port build e2fsck       # or that of the system
    dd if=qemu/vhdd.img of=root.img bs=512 skip=535
    ports/build/host/bin/e2fsck -f root.img
    dd if=root.img of=qemu/vhdd.img bs=512 seek=535 conv=notrunc

FAT32 is still there for other disks and partitions: `mount /dev/hda3 /mnt`. The kernel takes
as root the first ext2 or FAT32 partition.

## Tests

`make test` adds two partitions: `hda3`, FAT32, mounted on `/fat`, and `hda4`, a small ext2
with 1 KiB blocks. `tests/fs/ext2.c` compares random operations with a copy in memory, fills
the disk, and looks after the reboot for what it left. At the end `fsck.fat` and `e2fsck`
check every partition.
