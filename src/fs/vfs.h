#ifndef FS_VFS_H
#define FS_VFS_H

#include <fs/file.h>
#include <fs/path.h>

/*
 * Path namespace (interim, until the real VFS with mount table and vnodes):
 * every path is absolute and normalized (path_resolve) and dispatched by
 * prefix: /dev/... to devfs.c, /proc/... to procfs.c, anything else to the
 * FAT32 root filesystem (fat32/vfat.c). Functions return 0 or -errno.
 */

/* Mounts the FAT32 partition of the boot disk on / */
int vfs_mount_root(void);
int vfs_open(const char *path, int flags, mode_t mode, struct file **out);
int vfs_stat(const char *path, struct stat *st);
int vfs_unlink(const char *path);
int vfs_mkdir(const char *path, mode_t mode);
int vfs_rmdir(const char *path);
int vfs_truncate(const char *path, off_t length);
int vfs_rename(const char *from, const char *to);
/* Writes every cached change of the root filesystem back to the disk */
void vfs_sync(void);

/* Fills a struct butos_dirent at buf + *used if it fits in size: 0, or -1 when full */
int dirent_emit(void *buf, size_t size, size_t *used, uint32_t ino, uint32_t off,
                unsigned char type, const char *name);

#endif
