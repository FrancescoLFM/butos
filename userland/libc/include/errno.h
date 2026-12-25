#ifndef _ERRNO_H
#define _ERRNO_H

#include <butos/errno.h>

/* Linux numbers the kernel never returns, for source compatibility */
#ifndef EOVERFLOW
#define EIDRM           43
#define ENOSTR          60
#define ENODATA         61
#define ETIME           62
#define ENOSR           63
#define ENOLINK         67
#define EPROTO          71
#define EMULTIHOP       72
#define EBADMSG         74
#define EOVERFLOW       75
#define EUSERS          87
#define ENOTSOCK        88
#define EDESTADDRREQ    89
#define EMSGSIZE        90
#define EPROTOTYPE      91
#define ENOPROTOOPT     92
#define EPROTONOSUPPORT 93
#define EAFNOSUPPORT    97
#define EADDRINUSE      98
#define EADDRNOTAVAIL   99
#define ENETDOWN       100
#define ENETUNREACH    101
#define ENETRESET      102
#define ECONNABORTED   103
#define ECONNRESET     104
#define ENOBUFS        105
#define EISCONN        106
#define ENOTCONN       107
#define ECONNREFUSED   111
#define EHOSTUNREACH   113
#define ESTALE         116
#define EDQUOT         122
#define EOWNERDEAD     130
#define ENOTRECOVERABLE 131
#endif

/* No threads: errno is a plain global */
extern int errno;

extern char *program_invocation_name;
extern char *program_invocation_short_name;

#endif
