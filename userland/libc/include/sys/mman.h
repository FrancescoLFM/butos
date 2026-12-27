#ifndef _SYS_MMAN_H
#define _SYS_MMAN_H

#include <features.h>
#include <sys/types.h>
#include <butos/mman.h>

__BEGIN_DECLS

#define MAP_FAILED      BUTOS_MAP_FAILED
#define MS_ASYNC        1
#define MS_INVALIDATE   2
#define MS_SYNC         4
#define MCL_CURRENT     1
#define MCL_FUTURE      2
#define POSIX_MADV_NORMAL       0
#define POSIX_MADV_RANDOM       1
#define POSIX_MADV_SEQUENTIAL   2
#define POSIX_MADV_WILLNEED     3
#define POSIX_MADV_DONTNEED     4
#define MADV_NORMAL     0
#define MADV_DONTNEED   4

void   *mmap(void *, size_t, int, int, int, off_t);
int     munmap(void *, size_t);
int     mprotect(void *, size_t, int);
int     msync(void *, size_t, int);
int     mlock(const void *, size_t);
int     munlock(const void *, size_t);
int     mlockall(int);
int     munlockall(void);
int     madvise(void *, size_t, int);
int     posix_madvise(void *, size_t, int);
int     shm_open(const char *, int, mode_t);
int     shm_unlink(const char *);

__END_DECLS

#endif
