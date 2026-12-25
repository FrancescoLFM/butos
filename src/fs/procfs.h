#ifndef PROCFS_H
#define PROCFS_H

/*
 * procfs, mounted on /proc (procfs_fs_type in fs/vfs.h), generated from the
 * process table and kernel state:
 *   /proc/self                  symbolic link to the caller's <pid>
 *   /proc/<pid>/status          "Key:\tvalue" lines
 *   /proc/<pid>/stat            one line, the Linux field order
 *   /proc/<pid>/cmdline         arguments, each one NUL-terminated
 *   /proc/<pid>/cwd             link to the working directory
 *   /proc/<pid>/fd/<n>          link to what descriptor n refers to: opening
 *                               it reopens that file (or shares the pipe)
 *   /proc/meminfo uptime loadavg mounts partitions cpuinfo version filesystems
 * Text files are snapshots taken when they are opened; everything is
 * read-only.
 */

#endif
