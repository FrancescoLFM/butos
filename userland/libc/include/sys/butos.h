#ifndef _SYS_BUTOS_H
#define _SYS_BUTOS_H

/* Butos specific system calls */

#include <features.h>
#include <stddef.h>
#include <sys/types.h>
#include <butos/syscall.h>

__BEGIN_DECLS

int     klogctl_read(char *, size_t, int);          /* SYS_klog */
int     butos_meminfo(struct butos_meminfo *);      /* SYS_meminfo */
int     butos_reboot(int, int);                     /* SYS_reboot */
long    __syscall(long, ...);                       /* raw call, -errno on failure */
long    syscall(long, ...);                         /* sets errno, -1 on failure */

__END_DECLS

#endif
