# Signals and job control

You press Ctrl+C and the program ends. The program wasn't reading the keyboard; perhaps it was in an endless loop. Something had to break in from outside. That is a *signal*: a small number delivered to a process, at any moment, that makes it do something it wasn't doing.

## What can happen

For each of the 31 signals a process can choose:

- the **default** action: for most, to end; for `SIGCHLD`, nothing; for `SIGTSTP`, to stop;
- to **ignore** it;
- to **catch** it with a function of its own.

`SIGKILL` and `SIGSTOP` give no choice: there must be a way to get rid of any program. A signal can also be *blocked* for a while. It isn't lost, it stays *pending* until it is unblocked.

## Sending and delivering

Sending is almost nothing: a bit is set in the mask of the pending signals, and if the process was sleeping it is woken up. Even an interrupt handler can do it.

All the work is in the delivery, and it happens at one point only: when a thread is about to go back to user mode. There its registers are all saved in the trapframe, and it holds nothing of the kernel. This is why a program in an endless loop dies too: at most ten milliseconds later the timer brings it into the kernel, and on the way back the signal is found.

## Calling a function in someone else's program

If there is a handler, the kernel has to make the program call it, and then go on as if nothing had happened. It edits the trapframe:

```c [src/proc/signal.c]
    tf->useresp = sp;
    tf->eip = (uint32_t) act->sa_handler;
    tf->eax = (uint32_t) sig;
```

When the thread goes back to user mode it doesn't resume where it was, but at the first instruction of the handler. Where it was, all its registers, the floating point state and the mask of blocked signals have been written just before on its own stack, in a `struct sigframe`.

And at the end of the handler? It is an ordinary C function, and it returns with `ret` to the address on top of the stack. The kernel has put there the address of a piece of code that makes the system call `sigreturn`, which reads the frame back and restores everything.

Notice who holds the saved registers: the program. It could change them before returning, and some programs do so on purpose. So `sigreturn` can't trust them. It lets through only the harmless bits of EFLAGS, for instance, or a program could give itself the right to talk to the hardware.

## Exceptions become signals

A division by zero, a bad pointer, an invalid instruction: the [exception handler](../power-on/interrupts) sends the matching signal to the thread that made the mistake. By default the process ends, and the shell prints "Segmentation fault". A program that catches `SIGSEGV` can do something about it, even repair the page and continue.

## Job control

`Ctrl+Z` stops a program, `bg` lets it go on in the background, `fg` brings it back. Three ideas work together here:

- a **process group** is a set of processes that the shell treats as one, such as the commands of a pipeline;
- a **session** is all the groups of one login, with one terminal;
- the terminal knows which group is in the **foreground**.

When you press Ctrl+C the terminal driver sends `SIGINT` to the foreground group. The shell isn't in it, so it survives. If a program in the background tries to read from the terminal, it gets `SIGTTIN` and stops, otherwise it would steal the keys from the others.

```c [src/drivers/tty.c]
            if (cc[VINTR] && c == cc[VINTR])
                sig = SIGINT;
            else if (cc[VQUIT] && c == cc[VQUIT])
                sig = SIGQUIT;
            else if (cc[VSUSP] && c == cc[VSUSP])
                sig = SIGTSTP;
```

A stopped process is one whose threads don't go back to user mode. `SIGCONT` puts them in the queue again.

The kernel only gives these tools. It's the shell that makes the groups, says which one is in the foreground and prints "Stopped".

## Limits

There are no real-time signals, which are queued: here, two equal signals sent before the first is delivered are one. No core files either; `128 + signal` as exit status is all that remains of a crash.

## Try it

```sh
trap 'echo caught' INT; kill -INT $$; trap - INT
sleep 100                   # press Ctrl+Z
jobs; bg; jobs; kill %1
sh -c 'kill -SEGV $$'; echo $?
```

## Sources

`src/proc/signal.c`, `src/drivers/tty.c`, `userland/sh/jobs.c`
