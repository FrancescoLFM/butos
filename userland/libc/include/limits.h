#ifndef _LIMITS_H
#define _LIMITS_H

#define CHAR_BIT    8
#define SCHAR_MIN   (-128)
#define SCHAR_MAX   127
#define UCHAR_MAX   255
#ifdef __CHAR_UNSIGNED__
#define CHAR_MIN    0
#define CHAR_MAX    255
#else
#define CHAR_MIN    (-128)
#define CHAR_MAX    127
#endif
#define SHRT_MIN    (-32768)
#define SHRT_MAX    32767
#define USHRT_MAX   65535
#define INT_MIN     (-2147483647-1)
#define INT_MAX     2147483647
#define UINT_MAX    4294967295U
#if defined(__LP64__) || defined(_LP64)
#define LONG_MAX    0x7fffffffffffffffL
#define LONG_BIT    64
#else
#define LONG_MAX    0x7fffffffL
#define LONG_BIT    32
#endif
#define LONG_MIN    (-LONG_MAX-1)
#define ULONG_MAX   (2UL*LONG_MAX+1)
#define LLONG_MAX   0x7fffffffffffffffLL
#define LLONG_MIN   (-LLONG_MAX-1)
#define ULLONG_MAX  (2ULL*LLONG_MAX+1)
#define WORD_BIT    32
#define MB_LEN_MAX  4

#define SSIZE_MAX   LONG_MAX

/* Butos limits */
#define ARG_MAX         131072
#define CHILD_MAX       64
#define OPEN_MAX        256
#define LINK_MAX        1
#define MAX_CANON       255
#define MAX_INPUT       255
#define NAME_MAX        255
#define PATH_MAX        4096
#define PIPE_BUF        4096
#define LINE_MAX        2048
#define HOST_NAME_MAX   64
#define LOGIN_NAME_MAX  32
#define TTY_NAME_MAX    32
#define NGROUPS_MAX     32
#define IOV_MAX         1024
#define SYMLOOP_MAX     8
#define PTHREAD_KEYS_MAX                128
#define PTHREAD_DESTRUCTOR_ITERATIONS   4
#define PTHREAD_STACK_MIN               16384
#define TZNAME_MAX      6
#define RE_DUP_MAX      255
#define PAGESIZE        4096
#define PAGE_SIZE       PAGESIZE
#define FILESIZEBITS    32
#define NZERO           20
#define NL_ARGMAX       9
#define NL_TEXTMAX      2048
#define NL_LANGMAX      32
#define NL_MSGMAX       32767
#define NL_SETMAX       255

#define BC_BASE_MAX         99
#define BC_DIM_MAX          2048
#define BC_SCALE_MAX        99
#define BC_STRING_MAX       1000
#define COLL_WEIGHTS_MAX    2
#define EXPR_NEST_MAX       32
#define CHARCLASS_NAME_MAX  14

/* POSIX minimum values */
#define _POSIX_ARG_MAX          4096
#define _POSIX_CHILD_MAX        25
#define _POSIX_LINK_MAX         8
#define _POSIX_MAX_CANON        255
#define _POSIX_MAX_INPUT        255
#define _POSIX_NAME_MAX         14
#define _POSIX_NGROUPS_MAX      8
#define _POSIX_OPEN_MAX         20
#define _POSIX_PATH_MAX         256
#define _POSIX_PIPE_BUF         512
#define _POSIX_SSIZE_MAX        32767
#define _POSIX_STREAM_MAX       8
#define _POSIX_TZNAME_MAX       6
#define _POSIX_HOST_NAME_MAX    255
#define _POSIX_LOGIN_NAME_MAX   9
#define _POSIX_TTY_NAME_MAX     9
#define _POSIX_SYMLOOP_MAX      8
#define _POSIX_RE_DUP_MAX       255
#define _POSIX2_BC_BASE_MAX     99
#define _POSIX2_BC_DIM_MAX      2048
#define _POSIX2_BC_SCALE_MAX    99
#define _POSIX2_BC_STRING_MAX   1000
#define _POSIX2_COLL_WEIGHTS_MAX 2
#define _POSIX2_EXPR_NEST_MAX   32
#define _POSIX2_LINE_MAX        2048
#define _POSIX2_RE_DUP_MAX      255
#define _XOPEN_IOV_MAX          16
#define _XOPEN_NAME_MAX         255
#define _XOPEN_PATH_MAX         1024

#endif
