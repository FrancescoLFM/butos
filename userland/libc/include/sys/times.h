#ifndef _SYS_TIMES_H
#define _SYS_TIMES_H

#include <features.h>
#include <sys/types.h>
#include <butos/time.h>

__BEGIN_DECLS

clock_t times(struct tms *);

__END_DECLS

#endif
