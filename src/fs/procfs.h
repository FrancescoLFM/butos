#ifndef PROCFS_H
#define PROCFS_H

#include <fs/file.h>

/*
 * /proc, generated from the process table (interim, until the VFS):
 *   /proc/self              the calling process (same as /proc/<its pid>)
 *   /proc/<pid>/status      process table entry as text
 *   /proc/<pid>/cmdline     arguments, each one NUL-terminated
 *   /proc/meminfo, /proc/uptime
 * Files are read-only snapshots taken on open.
 */

#define PROCFS_ROOT         "/proc"

int procfs_open(const char *path, int flags, struct file **out);
int procfs_stat(const char *path, struct stat *st);

#endif
