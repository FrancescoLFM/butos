# The disk and its cache

A disk is an array of sectors of 512 bytes, and it only knows two commands: read these sectors, write these sectors. It is also slow. A mechanical disk takes about ten milliseconds to reach a point; in that time a processor executes millions of instructions. This chapter is about talking to the disk, and above all about not talking to it.

## Letting it work alone

The first driver of butos moved data two bytes at a time, with the processor reading a port of the disk controller over and over (*PIO*, programmed I/O). In an emulator each of those reads means leaving the virtual machine. It was unbearably slow.

With *DMA* (direct memory access) the controller writes into memory by itself. The driver prepares a table that says where the data goes, and gives the command:

```c [src/drivers/ata.c]
    while (left > 0) {
        uint32_t len = MIN(left, 0x10000 - (addr & 0xFFFF));

        table[n].addr = addr;
        table[n].len = (uint16_t) len;
        table[n].flags = 0;
        addr += len;
        left -= len;
        n++;
    }
```

The addresses are *physical*: the controller knows nothing about page tables. The odd computation of `len` is there because a piece can't cross a boundary of 64 KiB, an inheritance of the 1980s. PIO is still there, as a plan B when DMA fails.

One thing would surprise who knows other kernels: after giving the command, butos waits for the end in a loop, without putting the thread to sleep. In exchange, *file systems never sleep*. Since the kernel [isn't preemptible](../power-on/interrupts), an operation on a file system runs from start to end without anyone in between, and needs no locks. It is one of the most important simplifications of butos. On a slow real disk, the whole system would pause with each read.

## Block devices

Above the driver there is a small layer, `src/fs/blk.c`, that gives a name to each disk and to each partition: `hda` is the whole disk, `hda2` its second partition; USB disks are `sda`, `sdb` and so on, and they come and go. A partition is just an interval: the number of its first sector is added to every request. File systems see an array that begins from 0.

## The cache

Programs read the same things again and again: `/bin`, `/etc/passwd`, the directory where you are. So the blocks that were read are kept in memory, as long as there is room.

```c [src/fs/bcache.h]
struct buf {
    uint32_t lba;
    int refcount;
    int valid;
    int dirty;
    uint8_t *data;
    struct buf *hash_next;
    struct buf *lru_prev, *lru_next;
};
```

Each buffer is in two structures at once. A hash table finds it by block number. A list keeps them in order of use: when room is needed, the one unused for longest goes (*LRU*, least recently used). While someone is using a buffer, its counter prevents it from being recycled.

The cache of the root file system takes a sixteenth of the memory: 48 MiB of the 768 in use.

### Before being asked

Who reads block 10 of a file will most likely want 11 and 12. If they are next to each other on the disk, the file system asks for all of them with one request (*read-ahead*). A request for 64 KiB costs little more than one for 4.

### Writing later

A write only changes the buffer in memory and marks it *dirty*. The disk is updated later, all at once. If a program writes a file one byte at a time, the disk sees one write. When the time comes, the dirty blocks are sorted by position, and those in a row go together:

```c [src/fs/bcache.c]
        while (i + run < n && run < c->run_max && list[i + run]->lba == list[i]->lba + run)
            run++;
```

The price: if the machine loses power, what is only in memory is lost. Butos is prudent. The cache is written when a file that was modified is closed, and at every operation that changes a directory. A system like Linux waits for up to thirty seconds, and protects itself with a journal.

## Try it

```sh
grep KernelHeap /proc/meminfo
time cat /usr/bin/* > /dev/null     # from the disk
time cat /usr/bin/* > /dev/null     # from memory
```

The second time is faster, but not by much: the "disk" is a file on your computer, which keeps it in its own cache. On a real disk the difference is large. `KernelHeap` is mostly the cache of the disk.

## Sources

`src/drivers/ata.c`, `src/fs/blk.c`, `src/fs/bcache.c`
