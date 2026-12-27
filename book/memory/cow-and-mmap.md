# Copy-on-write and mmap

On Unix a new process is made by `fork`, which duplicates the one that calls it. Very often the next thing the child does is to run another program, throwing the copy away. If `fork` really copied the memory, starting `ls` from a shell would copy the whole shell for nothing.

## Copy later, or never

After a `fork`, parent and child have the same frames in their page tables, marked read-only on both sides:

```c [src/mm/vmm.c]
            if (!(table[j] & (PTE_DEVICE | PTE_SHARED)))
                table[j] &= ~PTE_W;
...
            if (!(table[j] & PTE_DEVICE))
                pmm_ref(table[j] & ~0xFFFu);
```

As long as they only read, nobody can tell. At the first write the processor raises a fault: the page is there, but it can't be written. The kernel looks at the region, which says that writing *is* allowed, and understands: it's a shared page, time to copy it.

```c [src/mm/vmm.c]
    if ((*pte & (PTE_SHARED | PTE_DEVICE | PTE_W)) || pmm_refs(frame) <= 1)
        return 0;
    copy = copy_frame(frame);
    if (copy == 0)
        return -ENOMEM;
    *pte = copy | (*pte & 0xFFF);
    pmm_free(frame);
```

The count of the users of the frame shows its worth in the first line. If the other process has gone, or has already made its own copy, there is only one user left: nothing to copy, the page just becomes writable again.

The kernel itself has to respect the trick. When `read` writes into a buffer of the program, that page may be shared too. The processor is told (bit WP of CR0) to apply the read-only mark to ring 0 as well, so the copy made by the kernel takes the same fault, and the same road.

## Files in memory

`mmap` makes a file appear in the address space. No `read`, no buffer: you access the bytes, and the page fault goes and gets them. There are two kinds:

- `MAP_PRIVATE`: what you write is yours. The page is copied at the first write, with the mechanism above. This is how programs and libraries are loaded: ten running copies of `sh` have its code in memory once, while everyone has their own variables;
- `MAP_SHARED`: what you write is seen by everyone who has the file mapped, and reaches the file.

For both it takes a place where the pages of a file are kept, one for all the processes. It is the *object*:

```c [src/mm/vmobj.h]
struct vmobj {
    struct vnode *vnode;    /* referenced, NULL for anonymous memory */
    struct vma *maps;       /* regions, linked through obj_next */
    uintptr_t *frames;      /* by page number, 0: not there; VMOBJ_DIRTY may be set */
    uint32_t nframes;
    int ntext;              /* regions that are programs running */
};
```

A file has at most one, for as long as something maps it. A fault in a region with an object asks it for a page; the object reads it from the file if it isn't there yet.

An object without a file is memory shared between processes: that is `mmap(MAP_SHARED | MAP_ANONYMOUS)`.

## Who wrote on this page?

A write to a shared page doesn't go through the kernel: it is a normal instruction. How does the kernel know that the file has to be updated? The processor tells: it sets a bit, *dirty*, in the entry of the page table. `mm_collect_dirty` gathers those bits from every process that maps the object, and the marked pages are written back at `msync`, `fsync`, `sync`, when somebody reads the file, or when the last region goes away.

`read` and `write` on the same file go through another door, the block cache. The two must agree, so `write` also updates the pages of the object if there is one, and `read` first writes back those that changed. A system with one cache for both, like Linux, doesn't have this problem; it has others.

## Don't touch what is running

If the code of a program is read from its file while it runs, what happens when somebody writes to that file? The program would find itself with a mix of old and new code. So the object counts the regions that are running programs, and opening such a file for writing fails with `ETXTBSY`, "Text file busy". To replace a program you create a new file and rename it over the old one: who was running the old one goes on with it.

## Try it

```sh
cat > cow.c <<'END'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void)
{
    size_t n = 100 << 20;
    char *p = malloc(n);
    memset(p, 1, n);
    system("free");
    if (fork() == 0) {
        system("free");         /* the same memory */
        memset(p, 2, n);
        system("free");         /* 100 MiB more */
        _exit(0);
    }
    wait(NULL);
    printf("%d\n", p[0]);       /* still 1 */
    return 0;
}
END
cc -o cow cow.c && ./cow
```

And for the busy file, as root:

```sh
cp /bin/sleep /tmp/s; /tmp/s 5 & sleep 1; echo x > /tmp/s
```

## Sources

`src/mm/vmm.c`, `src/mm/vmobj.c`, `src/mm/vmobj.h`, `src/sys/sys_mm.c`
