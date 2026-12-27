# ext2

A file system turns an array of blocks into a tree of files. ext2, born with Linux in 1993, is the ideal one to learn from: it has everything that is needed and little else, and its descendants are still the default on many Linux systems.

## What is on the disk

The partition is divided into blocks (4 KiB here) and blocks are gathered in *groups* of 128 MiB. Each group has:

- a **bitmap of blocks**, one bit each: taken or free;
- a **bitmap of inodes**;
- the **table of inodes**;
- the data.

At the beginning there is the *superblock*, with sizes and counters. Groups exist to keep near what is used together: a file has its blocks, if possible, in the same group as its inode, and the head of the disk travels less.

## Inodes

An *inode* is a file: owner, permissions, times, size, and where the data is. It has everything but the name. The names are in the directories, which are files too, made of pairs (name, inode number).

This separation is the reason why a file can have two names (`ln`), why renaming doesn't move data, and why `mv` in the same file system is instant whatever the size.

```sh
$ ls -i
     13 a.txt
     13 the-same-as-a.txt
```

## Where are the blocks of a file

An inode has room for 15 block numbers. The first 12 point to the data. For files larger than 48 KiB:

- the 13th points to a block full of numbers: 1024 more blocks, 4 MiB;
- the 14th to a block of blocks of numbers: 4 GiB;
- the 15th adds a third level.

Small files, which are nearly all, need no further reads; large files cost one or two more. `map_path` computes which way to go:

```c [src/fs/ext2/inode.c]
    if (index < EXT2_NDIR) {
        path[0] = index;
        return 0;
    }
    index -= EXT2_NDIR;
    if (index < p) {
        path[0] = EXT2_NDIR;
        path[1] = index;
        return 1;
    }
```

A pointer can be 0: there is a *hole*. If you write one byte at position one billion of a new file, only a few blocks are taken, and the rest reads as zeros. The image of the disk of butos, on your system, is a file of this kind.

## Directories

A directory is a sequence of records of variable length: inode number, length of the record, name. To delete an entry, the one before it is made longer, to swallow it. To find a name, everything is read in order.

It is a linear search: with 100,000 files in a directory it's slow. ext3 added an index for that. Butos doesn't use it, but knows it exists: when it changes a directory it removes the mark that says the index is good, so another system won't trust it.

## If the power goes out

Creating a file changes at least four blocks: the bitmap, the inode, the directory, the counters. If the machine stops half way, they disagree. For example, a block marked as taken that belongs to nobody.

ext3 solved this with a *journal*: first write what you are about to do, then do it. Butos doesn't have it. It limits the damage by writing often, and it borrows one idea from ext3, the *orphan list*. A file that was deleted while open has no name, but its blocks are still taken. Its inode is in a list that starts from the superblock, and the next mount frees what it finds there.

To put things back in order there is `e2fsck`, to be run from outside. It is also our examiner: at the end of `make test` it checks every ext2 partition that the tests have mistreated, and it must have nothing to say.

## Making one without mounting it

The image has to be created on macOS, which doesn't know ext2, and without being root. `scripts/mkext2.py` writes the file system directly: superblock, groups, inodes, directories, from a folder. It is about 400 lines of Python, and it's a good place to see the format without the complications of a driver.

## Try it

```sh
echo hello > a; ln a b; ln -s a c; ls -li a b c; rm a b c
cat > hole.c <<'END'
#include <stdio.h>
int main(void)
{
    FILE *f = fopen("hole", "w");
    fseek(f, 1000000000, SEEK_SET);
    fputc('x', f);
    return fclose(f);
}
END
cc -o makehole hole.c && ./makehole; ls -l hole; du hole; df -h /; rm hole
```

`a` and `b` have the same inode. The file with the hole has a billion bytes and takes 12 KiB on the disk: a block of data and two of pointers.

## Sources

`src/fs/ext2/ext2.c`, `src/fs/ext2/inode.c`, `src/fs/ext2/dir.c`, `src/fs/ext2/alloc.c`, `scripts/mkext2.py`, `doc/ext2.md`
