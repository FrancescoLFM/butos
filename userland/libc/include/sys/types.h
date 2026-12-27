#ifndef _SYS_TYPES_H
#define _SYS_TYPES_H

#include <features.h>
#include <stddef.h>
#include <butos/types.h>

typedef __b_pid_t       pid_t;
typedef __b_uid_t       uid_t;
typedef __b_gid_t       gid_t;
typedef __b_mode_t      mode_t;
typedef __b_dev_t       dev_t;
typedef __b_ino_t       ino_t;
typedef __b_nlink_t     nlink_t;
typedef __b_off_t       off_t;
typedef __b_time_t      time_t;
typedef __b_suseconds_t suseconds_t;
typedef __b_clock_t     clock_t;
typedef __b_clockid_t   clockid_t;
typedef __b_blksize_t   blksize_t;
typedef __b_blkcnt_t    blkcnt_t;
typedef __b_fsblkcnt_t  fsblkcnt_t;
typedef __b_fsfilcnt_t  fsfilcnt_t;
typedef __b_sigset_t    sigset_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef unsigned int    useconds_t;
typedef int             id_t;
typedef int             key_t;
typedef void           *timer_t;
typedef off_t           loff_t;

typedef unsigned char   u_char;
typedef unsigned short  u_short;
typedef unsigned int    u_int;
typedef unsigned short  ushort;
typedef unsigned int    uint;
typedef unsigned long   ulong;
typedef unsigned long   u_long;
typedef unsigned char   u_int8_t;
typedef unsigned short  u_int16_t;
typedef unsigned int    u_int32_t;
typedef unsigned long long u_int64_t;
typedef char           *caddr_t;

/* Old programs expect it from here */
#include <sys/select.h>

#endif
