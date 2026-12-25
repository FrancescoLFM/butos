#ifndef _BUTOS_SYSCALL_RAW_H
#define _BUTOS_SYSCALL_RAW_H

/*
 * Raw int $0x80 helpers for user space (libc, tests). Return the raw kernel
 * value: -errno on failure. EBP can't be named as an asm operand when it's
 * the frame pointer, so __syscall6 swaps it in by hand.
 */

#include <butos/syscall.h>

static inline long __syscall0(long n)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n) : "memory");
    return r;
}

static inline long __syscall1(long n, long a)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a) : "memory");
    return r;
}

static inline long __syscall2(long n, long a, long b)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b) : "memory");
    return r;
}

static inline long __syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

static inline long __syscall4(long n, long a, long b, long c, long d)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d) : "memory");
    return r;
}

static inline long __syscall5(long n, long a, long b, long c, long d, long e)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e)
                          : "memory");
    return r;
}

static inline long __syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    long r;
    /* EBX and EBP are loaded from memory: EBX may be the PIC register, EBP the frame pointer */
    long args[3] = { a, f, n };
    __asm__ __volatile__ (
        "push %%ebp \n"
        "push %%ebx \n"
        "mov 4(%%eax), %%ebp \n"
        "mov 0(%%eax), %%ebx \n"
        "mov 8(%%eax), %%eax \n"
        "int $0x80 \n"
        "pop %%ebx \n"
        "pop %%ebp \n"
        : "=a"(r)
        : "a"(args), "c"(b), "d"(c), "S"(d), "D"(e)
        : "memory");
    return r;
}

#endif
