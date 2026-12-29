# kmain, interrupts and the timer

`kmain` is the table of contents of the kernel. Each line makes something work that the following ones need:

```c [src/main.c]
    gdt_init();
    idt_init();
    serial_init();
    console_init();

    mem = memmap_init();
    vmm_init(mem);
    pmm_init(mem, KERNEL_PHYS_LOAD, virt_to_phys(__kernel_end));
    kheap_init();
    fpu_init();
    video_init();
    proc_init();
```

The console comes early, so that anything that goes wrong afterwards can be printed. Memory comes before anything that allocates. At the end, `kmain` waits for the disk that the computer started from (a USB one takes a second or two to show up), mounts the root file system, starts the first program, `/sbin/init`, and becomes the *idle* thread: what runs when nothing else wants to.

After that, the kernel never runs on its own again. It only reacts. This chapter is about what it reacts to.

## Three reasons to stop

The processor leaves what it is doing and enters the kernel for:

- an **exception**: the instruction can't be completed. A division by zero, a page that isn't there;
- an **interrupt**: a device wants attention. A key, a packet, the timer;
- a **system call**: the program asks, with the instruction `int $0x80`.

All three work in the same way. Each reason has a number from 0 to 255, and a table, the IDT, has the address of a function for each. The processor pushes on the stack where it was and jumps.

If it was in a program, which stack? Not the one of the program: it could be anywhere, even unmapped. The processor takes the address of the kernel stack from a structure called TSS, and the scheduler writes there the stack of the thread it is about to run.

## One door

Small stubs, one for each number, all lead to the same piece of assembly:

```asm [src/arch/isr.s]
isr_common:
    pusha
    push    %ds
    push    %es
    push    %fs
    push    %gs
...
    push    %esp
    call    trap_dispatch
    add     $4, %esp
```

After those pushes the top of the stack is, byte for byte, a C structure with all the registers: `struct trapframe`. Its address is the argument of the C function. This small trick is at the root of much that follows: *a program that isn't running is a trapframe on a kernel stack*. To change what a program will see when it goes on, change the trapframe. To create a process that returns 0 from `fork`, write 0 in its `eax`.

`trap_dispatch` looks at the number and chooses. The interesting part is the end:

```c [src/arch/idt.c]
    /* Rescheduling and signal delivery only happen on the way back to user mode */
    if (user)
        return_to_user(tf);
```

If the interrupt arrived while the *kernel* was working, it is handled and the kernel goes on where it was. Nobody takes the processor away from kernel code: it gives it up when it decides to wait. In the words of the trade, the kernel is *not preemptible*. This makes everything else simpler. A function that doesn't sleep can change shared data without locks, as long as interrupt handlers don't touch the same data; if they do, it turns interrupts off for a moment, with `irq_save` and `irq_restore`.

## Interrupts of devices

The interrupt lines of the devices, 16 of them, go through a chip (the 8259 PIC, two of them in a chain) that turns a line into a number. A driver registers a function for its line. PCI devices have to share lines, so there may be more than one:

```c [src/arch/idt.c]
    for (int i = 0; i < IRQ_SHARED_MAX && irq_handlers[irq][i] != NULL; i++)
        irq_handlers[irq][i](tf);
```

Every handler is called, and each asks its own device whether it was the one.

## The heartbeat

One interrupt has nothing to do with the outside world. The timer, a chip from the first PC, is set to fire 100 times a second:

```c [src/arch/pit.c]
static void pit_handler(struct trapframe *tf)
{
    ticks++;
    sched_tick(tf);
    timers_run();
}
```

Without it, a program in an endless loop would keep the processor for ever. With it, at least every 10 milliseconds the kernel gets a chance to do something else. `ticks` is also the clock: the time of day is read from the battery-backed clock once, at boot, and from then on it is counted.

That sets the resolution of everything that waits. A program that asks to sleep for one millisecond sleeps until a tick comes.

## Try it

```sh
dmesg | head                # what the kernel printed while starting
time sleep 0.001            # a millisecond becomes a tick or two
```

To see an exception reach a program, make one:

```sh
cat > zero.c <<'END'
int main(void)
{
    volatile int a = 1, b = 0;
    return a / b;
}
END
cc -o zero zero.c && ./zero; echo "status $?"
```

The status is 136: 128 plus 8, the number of the signal `SIGFPE`. How an exception becomes a signal is in [Signals and job control](../processes/signals).

## Sources

`src/main.c`, `src/arch/idt.c`, `src/arch/isr.s`, `src/arch/gdt.c`, `src/arch/pic.c`, `src/arch/pit.c`
