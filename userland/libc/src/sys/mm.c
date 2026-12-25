/* Memory management calls */

#include <unistd.h>
#include <stdint.h>
#include <sys/mman.h>
#include "../internal/syscall.h"

static unsigned long cur_brk;

int brk(void *addr)
{
    unsigned long r = (unsigned long) __syscall1(SYS_brk, (long) addr);

    cur_brk = r;
    if (r != (unsigned long) addr) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

void *sbrk(intptr_t inc)
{
    unsigned long old, r;

    if (!cur_brk)
        cur_brk = (unsigned long) __syscall1(SYS_brk, 0);
    old = cur_brk;
    if (inc == 0)
        return (void *) old;
    r = (unsigned long) __syscall1(SYS_brk, (long) (old + inc));
    if (r != old + inc) {
        errno = ENOMEM;
        return (void *) -1;
    }
    cur_brk = r;
    return (void *) old;
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    long r = __syscall6(SYS_mmap, (long) addr, (long) len, prot, flags, fd, off);

    if ((unsigned long) r > -4096UL) {
        errno = (int) -r;
        return MAP_FAILED;
    }
    return (void *) r;
}

int munmap(void *addr, size_t len)
{
    return __sc2(SYS_munmap, addr, len);
}

int mprotect(void *addr, size_t len, int prot)
{
    return __sc3(SYS_mprotect, addr, len, prot);
}

int msync(void *addr, size_t len, int flags)
{
    (void) addr;
    (void) len;
    (void) flags;
    return 0;
}

int mlock(const void *addr, size_t len)
{
    (void) addr;
    (void) len;
    return 0;
}

int munlock(const void *addr, size_t len)
{
    (void) addr;
    (void) len;
    return 0;
}

int mlockall(int flags)
{
    (void) flags;
    return 0;
}

int munlockall(void)
{
    return 0;
}

int madvise(void *addr, size_t len, int advice)
{
    (void) addr;
    (void) len;
    (void) advice;
    return 0;
}

int posix_madvise(void *addr, size_t len, int advice)
{
    (void) addr;
    (void) len;
    (void) advice;
    return 0;
}

int getpagesize(void)
{
    return 4096;
}
