#ifndef _SYS_SELECT_H
#define _SYS_SELECT_H

#include <features.h>
#include <sys/types.h>
#include <butos/time.h>
#include <string.h>

__BEGIN_DECLS

#define FD_SETSIZE 1024

typedef struct {
    unsigned long fds_bits[FD_SETSIZE / (8 * sizeof(unsigned long))];
} fd_set;

#define __FD_BITS       (8 * (int) sizeof(unsigned long))
/* Historical names, for programs that look inside */
typedef unsigned long fd_mask;
#define NFDBITS         __FD_BITS
#define FD_ZERO(s)      memset((s), 0, sizeof(fd_set))
#define FD_SET(d, s)    ((s)->fds_bits[(d) / __FD_BITS] |= (1UL << ((d) % __FD_BITS)))
#define FD_CLR(d, s)    ((s)->fds_bits[(d) / __FD_BITS] &= ~(1UL << ((d) % __FD_BITS)))
#define FD_ISSET(d, s)  (((s)->fds_bits[(d) / __FD_BITS] & (1UL << ((d) % __FD_BITS))) != 0)

int select(int, fd_set *__b_restrict, fd_set *__b_restrict, fd_set *__b_restrict,
           struct timeval *__b_restrict);
int pselect(int, fd_set *__b_restrict, fd_set *__b_restrict, fd_set *__b_restrict,
            const struct timespec *__b_restrict, const sigset_t *__b_restrict);

__END_DECLS

#endif
