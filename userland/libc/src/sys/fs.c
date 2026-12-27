/* Path based file system calls */

#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/mount.h>
#include "../internal/syscall.h"

int stat(const char *path, struct stat *st)
{
    return __sc2(SYS_stat, path, st);
}

int lstat(const char *path, struct stat *st)
{
    return __sc2(SYS_lstat, path, st);
}

int access(const char *path, int mode)
{
    return __sc2(SYS_access, path, mode);
}

int chdir(const char *path)
{
    return __sc1(SYS_chdir, path);
}

char *getcwd(char *buf, size_t size)
{
    char tmp[4096];
    long r;

    if (!buf) {
        r = __sc2(SYS_getcwd, tmp, sizeof tmp);
        if (r < 0)
            return NULL;
        if (size && (size_t) r > size) {
            errno = ERANGE;
            return NULL;
        }
        return strdup(tmp);
    }
    if (size == 0) {
        errno = EINVAL;
        return NULL;
    }
    r = __sc2(SYS_getcwd, buf, size);
    return r < 0 ? NULL : buf;
}

char *getwd(char *buf)
{
    return getcwd(buf, 4096);
}

char *get_current_dir_name(void)
{
    return getcwd(NULL, 0);
}

int unlink(const char *path)
{
    return __sc1(SYS_unlink, path);
}

int rmdir(const char *path)
{
    return __sc1(SYS_rmdir, path);
}

int mkdir(const char *path, mode_t mode)
{
    return __sc2(SYS_mkdir, path, mode);
}

int mkfifo(const char *path, mode_t mode)
{
    (void) path;
    (void) mode;
    errno = ENOSYS;
    return -1;
}

int mknod(const char *path, mode_t mode, dev_t dev)
{
    (void) path;
    (void) mode;
    (void) dev;
    errno = EPERM;
    return -1;
}

int rename(const char *old, const char *new)
{
    return __sc2(SYS_rename, old, new);
}

int link(const char *old, const char *new)
{
    return __sc2(SYS_link, old, new);
}

int symlink(const char *target, const char *path)
{
    return __sc2(SYS_symlink, target, path);
}

ssize_t readlink(const char *path, char *buf, size_t size)
{
    return __sc3(SYS_readlink, path, buf, size);
}

int truncate(const char *path, off_t len)
{
    return __sc2(SYS_truncate, path, len);
}

mode_t umask(mode_t mask)
{
    return (mode_t) __syscall1(SYS_umask, (long) mask);
}

int chmod(const char *path, mode_t mode)
{
    return __sc2(SYS_chmod, path, mode);
}

int chown(const char *path, uid_t uid, gid_t gid)
{
    return __sc3(SYS_chown, path, uid, gid);
}

int lchown(const char *path, uid_t uid, gid_t gid)
{
    return __sc3(SYS_lchown, path, uid, gid);
}

int utime(const char *path, const struct utimbuf *times)
{
    return __sc2(SYS_utime, path, times);
}

int utimes(const char *path, const struct timeval tv[2])
{
    struct utimbuf ub;

    if (!tv)
        return utime(path, NULL);
    ub.actime = tv[0].tv_sec;
    ub.modtime = tv[1].tv_sec;
    return utime(path, &ub);
}

int statvfs(const char *path, struct statvfs *buf)
{
    return __sc2(SYS_statvfs, path, buf);
}

int mount(const char *src, const char *target, const char *type, unsigned long flags,
          const void *data)
{
    return __sc5(SYS_mount, src, target, type, flags, data);
}

int umount(const char *target)
{
    return __sc1(SYS_umount, target);
}

int umount2(const char *target, int flags)
{
    (void) flags;
    return umount(target);
}

int chroot(const char *path)
{
    (void) path;
    errno = EPERM;
    return -1;
}

int acct(const char *path)
{
    (void) path;
    errno = ENOSYS;
    return -1;
}
