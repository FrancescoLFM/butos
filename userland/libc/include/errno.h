#ifndef _ERRNO_H
#define _ERRNO_H

#include <butos/errno.h>

/* Linux numbers the kernel never returns, for source compatibility */
#ifndef EIDRM
#define EIDRM           43
#define ENOSTR          60
#define ENODATA         61
#define ETIME           62
#define ENOSR           63
#define ENOLINK         67
#define EPROTO          71
#define EMULTIHOP       72
#define EBADMSG         74
#define EUSERS          87
#define ESTALE         116
#define EDQUOT         122
#define EOWNERDEAD     130
#define ENOTRECOVERABLE 131
#endif

/* Every thread has its own */
#ifdef __cplusplus
extern "C"
#endif
int *__errno_location(void);
#define errno (*__errno_location())

extern char *program_invocation_name;
extern char *program_invocation_short_name;

#endif
