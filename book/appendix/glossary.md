# Glossary

**Address space**: the addresses that a process can use, and what is behind them. [Address spaces](../memory/address-spaces)

**Block**: the unit of a file system, 4 KiB here. [ext2](../files/ext2)

**Copy-on-write**: sharing a page until someone writes on it. [Copy-on-write](../memory/cow-and-mmap)

**Direct map**: the part of the kernel's addresses that corresponds one to one to the physical memory. [Higher half](../power-on/higher-half)

**DMA**: a device reads or writes memory on its own. [The disk](../files/disk-and-cache)

**ELF**: the format of programs and libraries. [Running a program](../processes/exec)

**Exception**: the processor can't complete an instruction and calls the kernel. [Interrupts](../power-on/interrupts)

**File descriptor**: the number with which a process indicates an open file. [VFS](../files/vfs)

**Frame**: 4 KiB of physical memory. [Page frames](../memory/frames-and-heap)

**Frame buffer**: memory where every pixel of the screen is a number. [Frame buffer](../devices/framebuffer)

**Futex**: sleeping until a word of memory changes. [Threads](../processes/threads)

**GDT**: the table of the segments. [Protected mode](../power-on/higher-half)

**GOT**: the table with the addresses that the dynamic linker fills in. [Dynamic linker](../programs/dynamic-linker)

**IDT**: the table that associates a function to each interrupt. [Interrupts](../power-on/interrupts)

**Inode**: a file on the disk, without its name. [ext2](../files/ext2)

**Interrupt**: a device calls for the attention of the processor. [Interrupts](../power-on/interrupts)

**Line discipline**: the part of a terminal that handles echo, corrections and Ctrl+C. [Terminals](../devices/terminals)

**MBR**: the first sector of the disk. [Boot sector](../power-on/boot-sector)

**Page**: 4 KiB of virtual addresses. [Protected mode](../power-on/higher-half)

**Page fault**: access to a page that isn't there or doesn't allow it. [Address spaces](../memory/address-spaces)

**PIC**: the chip that collects the interrupts of the devices. [Interrupts](../power-on/interrupts)

**Preemption**: taking the processor away from who is using it. [Scheduler](../processes/scheduler)

**Pseudo terminal**: a terminal with a program at the other end. [Terminals](../devices/terminals)

**Relocation**: correcting an address when it becomes known. [Dynamic linker](../programs/dynamic-linker)

**Ring**: privilege level of the processor: 0 is the kernel, 3 the programs. [Protected mode](../power-on/higher-half)

**Set-user-ID**: a program that runs with the identity of its owner. [Users](../programs/init-and-users)

**Signal**: a notice that interrupts a process. [Signals](../processes/signals)

**System call**: a request of a program to the kernel. [System calls](../processes/system-calls)

**Trapframe**: the registers of a program, saved when it enters the kernel. [Interrupts](../power-on/interrupts)

**TSS**: the structure where the processor finds the address of the kernel stack. [Interrupts](../power-on/interrupts)

**VFS**: the layer that makes all the file systems look alike. [VFS](../files/vfs)

**Vnode**: a file in use, in the memory of the kernel. [VFS](../files/vfs)

**VMA**: an interval of addresses with the same properties. [Address spaces](../memory/address-spaces)

**Zombie**: a process that ended, whose parent hasn't asked how yet. [Scheduler](../processes/scheduler)
