# Address spaces and page faults

Every process believes it is alone in the machine. Its program is at `0x08048000`, its stack just below `0xC0000000`, and nothing it does can touch another process. The belief is kept up by the page tables: each process has its own, and `CR3` is changed when the processor passes from one to another.

<Diagram name="address-space" />

The top quarter is the kernel, the same in all the processes. Its pages are marked so that only ring 0 can use them: a program that reads there gets a fault.

## Regions

The page tables say where each page is *now*. They can't say what *should* be at an address where there is nothing yet. For this the kernel keeps, for each process, a list of *regions* (VMA, virtual memory areas):

```c [src/mm/vmm.h]
struct vma {
    uintptr_t start, end;   /* page aligned, end exclusive */
    uint32_t prot;
    enum vma_kind kind;
...
    struct vmobj *obj;      /* what it maps (mm/vmobj.h), NULL: private zeroed memory */
```

The code of the program is a region, readable and executable, that comes from a file. Its variables are another one, writable. Then the heap, the stack, each library, each `mmap`.

The regions are the promise; the page tables are what has been delivered so far.

## Delivered on demand

When a program asks for 100 MiB, the kernel adds a region and returns. No memory is taken. When the program touches a page for the first time, the processor finds nothing in the table and raises a *page fault*, exception 14. The kernel looks for the region, takes a frame, fills it with zeros, puts it in the table and returns. The instruction that failed runs again, and this time it works. The program never knows.

<Diagram name="fault" />

The function that decides is short enough to show almost whole:

```c [src/mm/vmm.c]
int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err)
{
    struct vma *v = mm_find_vma(mm, addr);
    int write = (err & PTE_W) != 0, r;
    uint32_t *pte;

    if (v == NULL || v->prot == PROT_NONE || (write && !(v->prot & PROT_WRITE)))
        return SIGSEGV;
    addr = ALIGN_DOWN(addr, PAGE_SIZE);
    if (!(err & PTE_P)) {
        r = mm_populate_page(mm, addr, v, write);
```

The processor gives an error code: whether the page was there, whether it was a write. No region, or a write where writing isn't allowed: the result is a signal, `SIGSEGV`, the famous "Segmentation fault". Otherwise the page is made. (The case of a page that is there but can't be written is the subject of the [next chapter](cow-and-mmap).)

This laziness is worth a lot. A program starts without being read whole from the disk, because its pages are loaded as they are executed. Stacks can be declared 8 MiB large and cost 8 KiB. And why zeros? Because the frame may have belonged to another process, with its passwords in it.

## When the kernel touches user memory

A program calls `read(fd, buf, n)`, and the kernel has to write to `buf`. What if the pointer is wrong? The kernel must not crash because a program passed garbage.

Checking every page before the copy would be slow, and wrong anyway: with threads, the answer could change in the meantime. Butos does what Linux does: it just tries. The copy is made in one place, `src/arch/usercopy.s`, and if a fault that can't be resolved comes from there, the handler changes the address to return to:

```c [src/arch/idt.c]
    /* A copy_{to,from}_user hit an invalid user address: it returns -EFAULT */
    if (tf->int_no == 14 && addr < USER_END && uaccess_fixup(tf))
        return;

    panic_trap(tf, exception_name(tf->int_no));
```

The copy function returns `-EFAULT` as if nothing had happened, and so does the system call. The last line is for faults anywhere else in the kernel: those are bugs of ours, and the system stops with a dump of the registers.

## Limits

i386 page tables have no bit that forbids execution, so `PROT_EXEC` is recorded but not enforced: data can be executed. There is no swap: when the frames are over, a page fault that needs one becomes a `SIGSEGV`.

## Try it

Three variables, three regions, and the addresses to compare with the drawing above:

```sh
cat > where.c <<'END'
#include <stdio.h>
#include <stdlib.h>
int global;
int main(void)
{
    int local;
    printf("code %p\nglobal %p\n", (void *) main, (void *) &global);
    printf("heap %p\nbig %p\n", malloc(10), malloc(10 << 20));
    printf("stack %p\n", (void *) &local);
    return 0;
}
END
cc -o where where.c && ./where; ./where
```

The second run gives the same numbers: they are addresses of two different processes. The large block doesn't come from the heap but from `mmap`. Then break the promise on purpose:

```sh
cat > null.c <<'END'
int main(void) { return *(volatile int *) 0; }
END
cc -o null null.c && ./null; echo "status $?"
```

139 is 128 plus 11, `SIGSEGV`.

## Sources

`src/mm/vmm.c`, `src/mm/vmm.h`, `src/arch/uaccess.c`, `src/arch/usercopy.s`, `doc/design.md`
