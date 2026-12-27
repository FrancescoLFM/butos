# Processes, threads and the scheduler

A machine with one processor runs one instruction at a time. Yet on the desktop there are the X server, the window manager, the panel, a terminal, the shell inside it. The kernel makes this work by switching from one to another, fast enough that nobody notices.

## Two structures

Unix used to have one concept, the process. With threads there are two, and butos keeps them apart:

- `struct process` is what is *owned*: address space, open files, working directory, user, children;
- `struct thread` is what *runs*: registers, kernel stack, state, signals blocked.

A process starts with one thread and may create others, which share everything the process owns. The scheduler only knows threads.

Each thread has a kernel stack of 16 KiB. When it enters the kernel, its user registers are saved at the top (the [trapframe](../power-on/interrupts)), and the rest is for the functions of the kernel that work for it. A thread that is waiting for a key is stopped in the middle of `read`, deep in the kernel, with its local variables on that stack.

<Diagram name="threads" />

## Changing stack

This is the whole switch:

```asm [src/arch/context.s]
switch_context:
    mov     4(%esp), %eax
    mov     8(%esp), %edx
    push    %ebp
    push    %ebx
    push    %esi
    push    %edi
    mov     %esp, (%eax)
    mov     %edx, %esp
    pop     %edi
    pop     %esi
    pop     %ebx
    pop     %ebp
    ret
```

It is called by one thread and returns in another. It saves on the stack the registers that a C function must preserve, stores the stack pointer, takes that of the other thread, and pops *its* registers. The `ret` goes back to where the other thread had called the same function, maybe minutes earlier.

A new thread has never called it. So its stack is prepared by hand, as if it had: the fake return address leads to a piece of code that restores the trapframe and goes to user mode.

## Who is next

`schedule` puts the current thread at the end of the queue, if it can still run, and takes the first one:

```c [src/proc/sched.c]
    next = rq_pop();
    if (next == NULL)
        next = idle_thread;
    need_resched = 0;
    next->state = THREAD_RUNNING;
    next->slice = SCHED_SLICE;
```

This is *round robin*: everyone in line, five ticks each (50 milliseconds), then to the back. There are no priorities. The rest of the function changes what belongs to a thread or a process: floating point registers, kernel stack in the TSS, page directory.

A thread leaves the processor in two ways. It may give it up, because it has to wait. Or its slice ends: the timer sets `need_resched`, and on the way back to user mode the kernel notices and calls `schedule`. The program doesn't have to cooperate: that is what *preemptive* means.

## Waiting

Who waits must not use the processor. For everything that can be waited for, there is a *wait queue*:

```c [src/fs/pipe.c]
    while (p->count == 0) {
        if (p->writers == 0)
            return 0;
        if (f->flags & O_NONBLOCK)
            return -EAGAIN;
        if (sleep_on(&p->read_wait, 0) == -EINTR)
            return -ERESTARTSYS;
    }
```

`sleep_on` takes the thread out of the running, puts it on the queue and calls `schedule`. When someone writes to the pipe, `wake_up` puts everybody on that queue back in line. The `while` isn't decoration: between the wakeup and the moment when the thread really runs, another one may have emptied the pipe. Whoever wakes up checks again.

You will find this loop everywhere: sockets, terminals, `wait`, locks. It is the most common pattern of the kernel.

When nobody wants to run, the *idle* thread executes `hlt`, which stops the processor until the next interrupt. Your laptop doesn't heat up because butos is showing a prompt.

## Birth and death

`fork` makes a process equal to its parent: a [copy-on-write](../memory/cow-and-mmap) address space, the same open files, a copy of the trapframe. One line makes them different:

```c [src/proc/proc.c]
    *t->tf = *current_thread->tf;
    t->tf->eax = 0;
```

The parent gets the number of the child, the child gets 0.

When a process ends, somebody may want to know how. So it doesn't disappear: memory and files are freed, but the structure stays, as a *zombie*, until the parent calls `wait` and collects the exit status. If the parent dies first, its children are given to process 1, `init`, which does nothing all day but wait for them.

One detail: a thread can't free its own kernel stack, because it is standing on it. It leaves a note in `reap_pending`, and the next thread to run does it.

## Try it

```sh
ps -ef
sleep 100 &
cat /proc/$!/status
yes > /dev/null & yes > /dev/null &
sleep 2; ps aux; kill %1 %2 %3
```

The two `yes` get about half of the processor each.

## Sources

`src/proc/sched.c`, `src/proc/proc.c`, `src/proc/proc.h`, `src/arch/context.s`
