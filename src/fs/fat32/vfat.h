#ifndef FS_FAT32_VFAT_H
#define FS_FAT32_VFAT_H

#include <fs/file.h>
#include <fs/fat.h>

/* Longest 8.3 name: 8 + '.' + 3 */
#define NAME_MAX_8_3    12

/* FAT32 root filesystem behind the interim VFS (fs/vfs.c), paths are absolute */
void vfat_mount(fat_fs_t *fs);
int vfat_open(const char *path, int flags, mode_t mode, struct file **out);
int vfat_stat(const char *path, struct stat *st);
int vfat_unlink(const char *path);
int vfat_mkdir(const char *path);
int vfat_rmdir(const char *path);
int vfat_truncate(const char *path, off_t length);
int vfat_rename(const char *from, const char *to);
void vfat_sync(void);

#endif
