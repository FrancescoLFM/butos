# Protected mode and the higher half

Two steps separate the loader from the kernel. The first is to leave the 16-bit world. The second is stranger: before the kernel runs its first instruction, the addresses it uses must stop being the ones on the memory chips.

## Protected mode

In *protected mode* registers have 32 bits, addresses reach 4 GiB, and the processor knows privilege levels, called rings: 0 for the kernel, 3 for programs. A segment is no longer a number to multiply by 16 but an index in a table, the GDT, that says where the segment begins, how long it is and who may use it.

Butos, like almost every system, makes the segments useless: they all begin at 0 and cover everything. Protection is the job of paging. The switch is one bit in a control register:

```asm [init/init.s]
    # Let's go in 32 bits protected mode
    mov     %cr0, %eax
    or      $0x01, %al
    mov     %eax, %cr0

    ljmp    $0x08, $init_protected
```

The jump loads the code segment from the new table. From here on the services of the BIOS are gone, but the whole memory can be reached, and the kernel can be copied to its place at 1 MiB:

```asm [init/init.s]
    movl    $(0x80 * SEC), %ecx
    movl    $kernel_start, %esi
    movl    $kernel_relocated_mem, %edi
    rep movsl
```

## Paging, in one paragraph

With *paging* on, no program sees physical addresses. The processor cuts every address in two: the top 20 bits are the number of a page of 4 KiB, the other 12 the position inside it. The page number goes through a table kept by the kernel, which gives the physical page, or *frame*, where the data really is, and what may be done with it. Each process can have its own table: the same address, in two processes, is two different things. The register CR3 says which table is in use.

On i386 the table has two levels. A *page directory* has 1024 entries of 4 MiB each; an entry points to a *page table* with 1024 entries of 4 KiB, or, with the bit called PS, to 4 MiB of memory at once.

## The kernel moves upstairs

Where should the kernel be, in this new map? It has to be mapped in every process, because an interrupt may arrive while any of them runs. Programs want to begin at low addresses. So the kernel takes the top: from `0xC0000000` up, the last GiB. This is the *higher half* (a quarter, in truth; the name stayed).

The kernel is linked as if it were at `0xC0100000`, while it lies at `0x00100000`. Stage 2, a C program of one function, makes the two agree:

```c [src/boot/startk.c]
    for (uint32_t i = 0; i < MAPPED_PAGES; i++) {
        uint32_t pde = (i * LARGE_PAGE) | PDE_PRESENT | PDE_WRITE | PDE_LARGE;

        page_directory[i] = pde;
        page_directory[(KERNEL_BASE / LARGE_PAGE) + i] = pde;
    }
```

The first 16 MiB of memory appear twice: at their own addresses and at `0xC0000000`. Both are needed for a moment. When the bit that turns paging on is set, the next instruction is fetched through the table, and it still has its old low address. If only the high copy existed, that instruction would be nowhere. The jump after it goes to the kernel, and the low copy is dropped soon after.

The kernel's own map, made later by `vmm_init`, keeps the idea and extends it to all the memory, up to 768 MiB. It is called the *direct map*, and it makes life easy: to reach the frame at physical address `p`, the kernel reads at `p + 0xC0000000`.

```c [src/mm/vmm.h]
static force_inline void *phys_to_virt(uintptr_t phys)
{
    return (void *) (phys + KERNEL_BASE);
}
```

The price is that limit of 768 MiB. A 32-bit kernel that wants more has to map and unmap frames as it needs them. Butos gives up the rest of the memory instead.

## First instructions in C

The entry point of the kernel does three things: zeroes the variables without an initial value (`.bss` isn't in the file, and nobody else clears it), sets a stack, and calls `kmain`.

```asm [src/entry.s]
    mov     $boot_stack_top, %esp
    xor     %ebp, %ebp
    call    kmain
```

The zero in EBP marks the end of the chain of stack frames: a backtrace knows where to stop.

## Try it

`make debug` starts QEMU stopped and attaches `gdb`, which stops at `kmain`. (When you leave, it ends *every* QEMU that is running on your machine.) There:

```text
(gdb) info registers eip esp cr3
(gdb) x/4i $eip
(gdb) x/4xb 0xc0100000
(gdb) x/4xb 0x00100000
```

The last two show the same bytes: the kernel, seen through the two maps of stage 2.

## Sources

`init/init.s`, `src/boot/startk.c`, `src/entry.s`, `src/butos.ld`, `src/mm/vmm.h`
