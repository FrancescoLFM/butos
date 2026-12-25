#ifndef FS_DEVFS_H
#define FS_DEVFS_H

#include <fs/file.h>

/*
 * Interim /dev (until the real devfs): console and tty (the system
 * console), null, zero. /dev itself lists them.
 */

#define DEVFS_ROOT  "/dev"

int devfs_open(const char *path, int flags, struct file **out);
int devfs_stat(const char *path, struct stat *st);

#endif
