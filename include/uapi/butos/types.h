#ifndef _BUTOS_TYPES_H
#define _BUTOS_TYPES_H

/*
 * Kernel/user ABI types. Only builtin C types here: this header is shared by
 * the kernel and the libc (installed in /usr/include/butos), which builds its
 * POSIX typedefs (off_t, pid_t...) on top of these.
 */

typedef int                 __b_pid_t;
typedef unsigned int        __b_uid_t;
typedef unsigned int        __b_gid_t;
typedef unsigned int        __b_mode_t;
typedef unsigned int        __b_dev_t;
typedef unsigned int        __b_ino_t;
typedef unsigned int        __b_nlink_t;
typedef long                __b_off_t;
typedef long                __b_time_t;
typedef long                __b_suseconds_t;
typedef long                __b_clock_t;
typedef int                 __b_clockid_t;
typedef long                __b_blksize_t;
typedef long                __b_blkcnt_t;
typedef unsigned long       __b_fsblkcnt_t;
typedef unsigned long       __b_fsfilcnt_t;
typedef unsigned long       __b_sigset_t;

#endif
