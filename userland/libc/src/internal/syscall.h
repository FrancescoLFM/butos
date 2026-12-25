#ifndef _LIBC_SYSCALL_H
#define _LIBC_SYSCALL_H

#include <errno.h>
#include <butos/syscall_raw.h>

/* Turns a raw kernel result into the C convention: -1 with errno set */
static inline long __sysret(long r)
{
    if ((unsigned long) r > -4096UL) {
        errno = (int) -r;
        return -1;
    }
    return r;
}

#define __sc0(n)                    __sysret(__syscall0(n))
#define __sc1(n, a)                 __sysret(__syscall1(n, (long) (a)))
#define __sc2(n, a, b)              __sysret(__syscall2(n, (long) (a), (long) (b)))
#define __sc3(n, a, b, c)           __sysret(__syscall3(n, (long) (a), (long) (b), (long) (c)))
#define __sc4(n, a, b, c, d)        __sysret(__syscall4(n, (long) (a), (long) (b), (long) (c), (long) (d)))
#define __sc5(n, a, b, c, d, e)     __sysret(__syscall5(n, (long) (a), (long) (b), (long) (c), (long) (d), (long) (e)))

#endif
