# FAT32

FAT was designed for floppy disks in 1977. Today it is on every USB stick and memory card, because everybody can read it. It was also the root file system of butos, before ext2. It's interesting for the opposite reason: how to offer Unix files on something that has never heard of owners, permissions or links.

## A table of arrows

The disk is divided into *clusters*. At the beginning there is a table, the File Allocation Table, with one number for each cluster: *which one comes next in the same file*. The directory entry gives the first cluster; from there you follow the arrows until a special value that means "end".

```c [src/fs/fat32/table.c]
    while (idx < index) {
        uint32_t next = fat_get(fs, c);

        if (FAT_IS_EOC(next) || !fat_valid_cluster(fs, next))
            return 0;
        c = next;
        idx++;
    }
```

A linked list, then. To read the end of a large file you have to go through all of it, link by link. The driver remembers the last cluster it found (`hint_idx`, `hint_clu`), so that reading a file in order costs one step at a time instead of starting over.

Since the whole file system depends on the table, there are two copies. The driver writes both.

## Names, layer upon layer

A directory entry is 32 bytes and has room for 8 characters of name and 3 of extension, upper case. Long names came in 1995, and had to be invisible to older systems. The solution is a famous hack: the name is split into pieces of 13 characters, stored in fake entries placed *before* the real one. They have a combination of attributes that made no sense, so DOS skipped them.

```text
"report 2026.txt"   fake entry, second piece
"..."               fake entry, first piece
REPORT~1.TXT        real entry: size, date, first cluster
```

The names are in UTF-16, while Unix programs use UTF-8: the driver converts at the border. And `README` and `readme` are the same file.

## What isn't there

| Unix wants | FAT has | What butos does |
|---|---|---|
| owner, group, permissions | nothing | hides them in the creation date |
| inode numbers | nothing | uses the position of the directory entry |
| hard and symbolic links | nothing | returns `EPERM` |
| deleted but open files | nothing | keeps the clusters until the last close |

The first row deserves an explanation. A directory entry has five bytes for the creation time, which POSIX doesn't have, and which few programs look at. Nine bits of permissions, three special ones, user and group take 36 bits. They fit, and there is room for a mark that says "this isn't a date". Other systems just see an odd one:

```c [src/fs/fat32/fat32.h]
 *     mode (12 bits) | uid (12 bits) << 12 | gid (12 bits) << 24
```

When FAT32 was the root of the system, this made users and `su` possible. It's a trick, with the defects of tricks: another system that rewrites the entry loses the permissions. That is one of the reasons for the move to ext2.

## Try it

Partitions can be mounted by root if you have a disk with one:

```sh
cat /proc/partitions
mkdir -p /mnt; mount /dev/hda3 /mnt
```

The image made by `make` has none. The one of the tests, `qemu/test.img`, does; `make test` creates it and checks it with `fsck.fat` at the end.

## Sources

`src/fs/fat32/fat32.h`, `src/fs/fat32/fat32.c`, `src/fs/fat32/table.c`, `src/fs/fat32/dir.c`
