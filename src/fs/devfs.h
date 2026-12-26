#ifndef FS_DEVFS_H
#define FS_DEVFS_H

/*
 * devfs, mounted on /dev: a flat directory of device nodes, fixed at mount
 * time (devfs_fs_type in fs/vfs.h):
 *   null zero full random urandom    memory devices (major 1)
 *   ptmx pts/<n>                     pseudo terminals (drivers/pty.c)
 *   console tty ttyS0                terminals (drivers/tty.c)
 *   hda hda1 ...                     the boot disk and its partitions (fs/blk.c)
 *   fd stdin stdout stderr           symbolic links into /proc/self/fd
 * chmod/utime are accepted and ignored, nothing can be created.
 */

#endif
