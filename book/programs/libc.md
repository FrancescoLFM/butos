# The C library

System calls are few and rough: `write` takes bytes, not `%d`. `malloc` isn't one of them, nor is `printf`, `qsort`, `strlen`. What programmers call "C" is mostly a library, and without one no program written for Unix can even be compiled.

Butos has its own, in `userland/libc/`: about 28,000 lines, not much less than the kernel.

## Before main

A program doesn't start from `main`. The [kernel jumps](../processes/exec) to `_start`, with the arguments on the stack:

```asm [userland/libc/crt/crt1.s]
_start:
    xorl %ebp, %ebp             # outermost frame for backtraces
    movl %esp, %eax             # -> argc
    andl $-16, %esp             # the ABI wants a 16 byte aligned stack at calls
    subl $8, %esp
    pushl %eax
    pushl $main
    call __libc_start
```

`__libc_start` finds `environ`, prepares the memory of the thread, runs the constructors, and at last:

```c [userland/libc/src/start/libc_start.c]
    exit(main(argc, argv, envp));
```

There it is: the value returned by `main` becomes the exit status. And `exit` isn't immediate. It calls the functions registered with `atexit`, then writes what is left in the buffers of `stdio`. A program killed by a signal doesn't pass from here, and loses the last lines it "printed".

## errno

The kernel returns a negative number for errors. The C convention is different: -1, and the reason in `errno`. The translation is in one function:

```c [userland/libc/src/internal/syscall.h]
static inline long __sysret(long r)
{
    if ((unsigned long) r > -4096UL) {
        errno = (int) -r;
        return -1;
    }
    return r;
}
```

The comparison is between unsigned numbers because `mmap` can return an address above 2 GiB, which as a signed number would look negative.

## malloc

`brk` and `mmap` give whole pages; programs ask for 24 bytes. `malloc` buys wholesale and sells retail.

Each block has a small header with its size. From a block you can reach the next one by adding the size, and the previous one if it's free: so when a block is freed it can be merged with its neighbors at once, without searching. The free ones are in 96 lists, by size, and finding one of the right size takes little time. Blocks of 256 KiB or more have a mapping of their own, and really go back to the system when freed.

## printf, or the difficulty of 0.1

Integers are easy. But 0.1 doesn't exist in binary: the nearest `double` is 0.1000000000000000055511151231257827... How many digits should be printed, and are they right?

The simple way, multiplying by 10 and taking the digits, accumulates errors. The library computes with integers as long as needed, in `userland/libc/src/fp/`, so each digit is the right one, even for `printf("%f", 1e300)`, which has 301 of them before the dot. The same goes for reading: `strtod` always gives the nearest number. If you print with 17 digits and read again, you find the same bits.

## Two forms

The library is compiled twice. `libc.a` is copied into programs (*static*); `libc.so.1` is one file shared by all of them, and it's the [next chapter](dynamic-linker). `init` and `sh` are static on purpose: if `/lib` breaks, there must be something left to repair it with.

## How far does it go

C99 whole, a large part of POSIX, and what was needed to compile X and GTK: `iconv`, `gettext`, threads, regular expressions. The functions are tested twice: on the host, comparing the results with its library, and inside butos.

Not there: locales, except for the names of days and months in Italian; `pthread_cancel`; the more obscure corners of `wchar.h`.

## Try it

```sh
cat > f.c <<'END'
#include <stdio.h>
#include <unistd.h>
int main(void)
{
    printf("%.20f\n%.3f %a\n", 0.1, 2.0005, 0.1);
    printf("lost");
    fflush(NULL);
    printf(" or not");
    _exit(0);
}
END
cc -o f f.c && ./f; echo
```

`_exit` is the system call, without the cleaning up: " or not" stays in the buffer, for ever.

## Sources

`userland/libc/crt/crt1.s`, `userland/libc/src/malloc/malloc.c`, `userland/libc/src/stdio/printf.c`, `doc/libc.md`
