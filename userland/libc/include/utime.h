#ifndef _UTIME_H
#define _UTIME_H

#include <features.h>
#include <sys/types.h>
#include <butos/stat.h>

__BEGIN_DECLS

int utime(const char *, const struct utimbuf *);

__END_DECLS

#endif
