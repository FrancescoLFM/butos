#ifndef _POLL_H
#define _POLL_H

#include <features.h>
#include <butos/poll.h>

__BEGIN_DECLS

#define POLLRDNORM  POLLIN
#define POLLRDBAND  POLLPRI
#define POLLWRNORM  POLLOUT
#define POLLWRBAND  POLLOUT

typedef unsigned long nfds_t;

int poll(struct pollfd *, nfds_t, int);

__END_DECLS

#endif
