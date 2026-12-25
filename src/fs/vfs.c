#include <fs/vfs.h>
#include <fs/devfs.h>
#include <fs/procfs.h>
#include <fs/disk.h>
#include <fs/fat.h>
#include <fs/fat32/vfat.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>
#include <butos/dirent.h>

/* Whether path is prefix or below it */
static int path_under(const char *path, const char *prefix)
{
    size_t len = strlen(prefix);

    return strncmp(path, prefix, len) == 0 && (path[len] == '\0' || path[len] == '/');
}

int vfs_mount_root(void)
{
    struct disk *disk;
    fat_fs_t *fs;

    disk = disk_init(ATA_DRIVE);
    if (disk == NULL)
        return -ENODEV;
    if (disk_set_offset(disk, FAT_PART_TYPE)) {
        disk_fini(disk);
        return -ENODEV;
    }
    fs = fat_fs_init(disk);
    if (fs == NULL) {
        disk_fini(disk);
        return -EIO;
    }
    vfat_mount(fs);

    return 0;
}

int vfs_open(const char *path, int flags, mode_t mode, struct file **out)
{
    if (path_under(path, DEVFS_ROOT))
        return devfs_open(path, flags, out);
    if (path_under(path, PROCFS_ROOT))
        return procfs_open(path, flags, out);

    return vfat_open(path, flags, mode, out);
}

int vfs_stat(const char *path, struct stat *st)
{
    if (path_under(path, DEVFS_ROOT))
        return devfs_stat(path, st);
    if (path_under(path, PROCFS_ROOT))
        return procfs_stat(path, st);

    return vfat_stat(path, st);
}

static int vfs_virtual(const char *path)
{
    return path_under(path, DEVFS_ROOT) || path_under(path, PROCFS_ROOT);
}

int vfs_unlink(const char *path)
{
    return vfs_virtual(path) ? -EPERM : vfat_unlink(path);
}

int vfs_mkdir(const char *path, mode_t mode)
{
    (void) mode;
    if (vfs_virtual(path))
        return vfs_stat(path, &(struct stat) { 0 }) == 0 ? -EEXIST : -EPERM;

    return vfat_mkdir(path);
}

int vfs_rmdir(const char *path)
{
    return vfs_virtual(path) ? -EBUSY : vfat_rmdir(path);
}

int vfs_truncate(const char *path, off_t length)
{
    return vfs_virtual(path) ? -EINVAL : vfat_truncate(path, length);
}

int vfs_rename(const char *from, const char *to)
{
    if (vfs_virtual(from) || vfs_virtual(to))
        return -EXDEV;

    return vfat_rename(from, to);
}

void vfs_sync(void)
{
    vfat_sync();
}

int dirent_emit(void *buf, size_t size, size_t *used, uint32_t ino, uint32_t off,
                unsigned char type, const char *name)
{
    size_t name_len = strlen(name);
    size_t reclen = ALIGN_UP(__builtin_offsetof(struct butos_dirent, d_name) + name_len + 1, 4);
    struct butos_dirent *d;

    if (*used + reclen > size)
        return -1;
    d = (struct butos_dirent *) ((uint8_t *) buf + *used);
    memset(d, 0, reclen);
    d->d_ino = ino;
    d->d_off = (__b_off_t) off;
    d->d_reclen = (unsigned short) reclen;
    d->d_type = type;
    memcpy(d->d_name, name, name_len + 1);
    *used += reclen;

    return 0;
}
