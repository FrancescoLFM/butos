# Page frames and the kernel heap

The kernel knows from the BIOS how much memory there is, and where: a real machine has holes in it (`src/mm/memmap.c`). It has to remember which parts of it are taken. There are two customers with different needs: the paging hardware, which wants whole pages of 4 KiB, and the kernel's own code, which wants 40 bytes for a structure. So there are two allocators, the second on top of the first.

## Frames

Physical memory is cut in *frames* of 4 KiB. One bit for each says whether it is taken. For 768 MiB, the most butos uses, that is 24 KiB of bits.

```c [src/mm/pmm.c]
static uint32_t bitmap[MAX_FRAMES / 32];
/* Users of each allocated frame: page tables of several processes, objects (mm/vmobj.c) */
static uint32_t refs[MAX_FRAMES];
static size_t total_frames;
static size_t free_frames;
/* Lowest frame that may be free */
static size_t hint;
```

`pmm_alloc` looks for a zero bit, 32 at a time, starting from the lowest frame that may be free. It returns a physical address, or 0 when there is no more memory: frame 0 belongs to the BIOS and is never given to anybody.

### Counting users

The array next to the bitmap is more interesting. A frame can be used in more than one place: after a `fork`, parent and child have the same pages; ten processes that run the same program have its code in memory once. Who may free such a frame? Nobody alone. So each frame has a counter: `pmm_ref` adds a user, `pmm_free` takes one away, and only the last one frees it for real.

```c [src/mm/pmm.c]
        if (f >= total_frames || !frame_used(f))
            panic("pmm_free: frame 0x%x is not allocated", f * PAGE_SIZE);
        if (--refs[f] > 0)
            continue;
```

The check on the first line is for our own bugs. A frame freed twice would be given to two owners, and the damage would show up much later, somewhere else. It is better to stop at once.

## The heap

`kalloc` and `kfree` are the `malloc` and `free` of the kernel. The heap is made of blocks one after the other, each with a header of 16 bytes:

```c [src/mm/kheap.c]
struct block {
    uint32_t size;          /* whole block, header included */
    uint32_t magic;
    struct block *next;     /* free blocks only */
    uint32_t pad;
};
```

The free ones are in a list sorted by address. To allocate, take the first block that is large enough and cut it. To free, put the block back in the list, and if it touches the one before or the one after, make them one: without this, memory would crumble into pieces too small to be of use.

When no block is large enough, the heap asks the frame allocator for at least 64 frames in a row. They need no mapping: thanks to the [direct map](../power-on/higher-half) all the memory already has an address in the kernel.

`magic` is a known number, one for blocks in use and one for free blocks. `kfree` of a pointer that didn't come from `kalloc`, or freed twice, finds the wrong number and stops the system with a message.

## Choices

There are faster designs. Linux keeps lists of objects of the same size, ready to use, and splits memory in powers of two to find large areas quickly. Here both searches are linear. It is fine for two reasons: `hint` makes the common case of the bitmap almost immediate, and the kernel allocates large things rarely.

The heap can run out, and `kalloc` can return `NULL`. The code that calls it must check and return `-ENOMEM` to the program: a kernel can't exit.

## Try it

```sh
cat /proc/meminfo
free
```

Start with `free`, then run a program that takes memory without using it, and one that uses it:

```sh
cat > eat.c <<'END'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void)
{
    char *p = malloc(100 << 20);
    system("free");
    memset(p, 1, 100 << 20);
    system("free");
    return 0;
}
END
cc -o eat eat.c && ./eat
```

The first `free` hardly notices the 100 MiB. The reason is in the [next chapter](address-spaces).

## Sources

`src/mm/pmm.c`, `src/mm/kheap.c`
