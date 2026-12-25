#ifndef _SYS_STATVFS_H
#define _SYS_STATVFS_H

#include <features.h>
#include <sys/types.h>
#include <butos/stat.h>

__BEGIN_DECLS

int statvfs(const char *__b_restrict, struct statvfs *__b_restrict);
int fstatvfs(int, struct statvfs *);

__END_DECLS

#endif
