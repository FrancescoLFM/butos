# System calls

A program in ring 3 can compute, and nothing else. It can't reach the disk, the screen, another process. For everything outside its own memory it has to ask the kernel. The list of what can be asked is the *system call* interface, and it is the real definition of an operating system: programs don't see anything else of it.

<Diagram name="syscall" />

## The convention

The number of the call goes in EAX, up to six arguments in EBX, ECX, EDX, ESI, EDI, EBP. Then `int $0x80`, the only one of the 256 interrupts that ring 3 may raise for this. The result comes back in EAX: a negative value between -4095 and -1 is an error code.

```c [include/uapi/butos/syscall_raw.h]
static inline long __syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
```

It is the convention of Linux on i386, but the numbers aren't the same: a Linux program doesn't run on butos without being compiled again.

## In the kernel

The dispatcher is a table of functions and one line that calls them:

```c [src/sys/syscall.c]
    if (nr < SYS_MAX && syscall_table[nr] != NULL)
        ret = syscall_table[nr]((long) tf->ebx, (long) tf->ecx, (long) tf->edx,
                                (long) tf->esi, (long) tf->edi, (long) tf->ebp);
    else
        ret = -ENOSYS;
```

The interrupts, off until here, are turned on just before: a system call may be long, and the clock must go on.

`ENOSYS` for unknown numbers matters more than it seems. A program compiled for a newer butos gets an error that it can handle, not a crash.

## Never trust the caller

Everything that comes from user mode may be wrong, by mistake or on purpose. The rules are few and have no exceptions:

- a pointer from a program is only used through `copy_from_user`, `copy_to_user` and `strncpy_from_user`, which check that it is below the kernel and [survive a fault](../memory/address-spaces);
- the data is copied into the kernel *first* and checked *afterwards*, on the copy. Otherwise another thread could change it between the check and the use;
- a new privileged operation begins with `if (!is_root()) return -EPERM;`.

Forgetting the first rule is the classic hole. If `read` wrote directly to any address it is given, any program could ask it to write over the kernel.

## An interface that doesn't change

The numbers and the structures are in `include/uapi/butos/`, included by both the kernel and the C library. These files are *frozen*: things are added at the end, never renumbered or moved. Programs already compiled depend on them.

The table of all the calls is in the [appendix](../appendix/syscalls). They are about 120. Linux has more than 400, but many of those are newer versions of older ones: butos could start from the good version.

## Interrupted

A program is waiting in `read`, and a signal arrives for it. The kernel must let it run its handler, so the wait is broken. What does `read` return?

Inside the kernel, `-ERESTARTSYS`, which no program ever sees. It means "nothing has been done, it can be started over". If the handler was installed with `SA_RESTART`, or there was no handler at all, the kernel moves the program counter back by two bytes, the length of `int $0x80`: the program executes the call again without knowing. Otherwise the call returns `EINTR`.

## Try it

This program does without the C library's `write`:

```sh
cat > raw.c <<'END'
#include <stdio.h>
#include <butos/syscall_raw.h>
int main(void)
{
    __syscall3(SYS_write, 1, (long) "hello\n", 6);
    printf("bad pointer: %ld\n", __syscall3(SYS_write, 1, 0xC0100000, 6));
    printf("no such call: %ld\n", __syscall0(9999));
    return 0;
}
END
cc -o raw raw.c && ./raw
```

-14 is `EFAULT`: the address belongs to the kernel, and it doesn't let you print it. -38 is `ENOSYS`.

## Sources

`src/sys/syscall.c`, `src/sys/sys_proc.c`, `src/arch/uaccess.c`, `include/uapi/butos/syscall.h`
