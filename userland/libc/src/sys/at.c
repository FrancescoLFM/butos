/* Calls with a path relative to an open directory, and those that change a
   file given its descriptor. The kernel only takes paths: the links of
   /proc/self/fd lead to the file itself, wherever it has been moved. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/time.h>
#include "../internal/syscall.h"

#define FD_PATH "/proc/self/fd/"
#define FD_PATH_MAX (sizeof FD_PATH + 12)

/* The path to give to the kernel, in `buf` if it isn't `path`; NULL on errors */
static const char *at(int dirfd, const char *path, char buf[PATH_MAX])
{
    int n;

    if (dirfd == AT_FDCWD || path[0] == '/')
        return path;
    if (!path[0]) {
        errno = ENOENT;
        return NULL;
    }
    if (fcntl(dirfd, F_GETFD) < 0)
        return NULL;
    n = snprintf(buf, PATH_MAX, FD_PATH "%d/%s", dirfd, path);
    if (n >= PATH_MAX) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    return buf;
}

int openat(int dirfd, const char *path, int flags, ...)
{
    char buf[PATH_MAX];
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    path = at(dirfd, path, buf);
    return path ? open(path, flags, mode) : -1;
}

int fstatat(int dirfd, const char *path, struct stat *st, int flags)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    if (!path)
        return -1;
    return (flags & AT_SYMLINK_NOFOLLOW) ? lstat(path, st) : stat(path, st);
}

int faccessat(int dirfd, const char *path, int mode, int flags)
{
    char buf[PATH_MAX];

    (void) flags;
    path = at(dirfd, path, buf);
    return path ? access(path, mode) : -1;
}

int unlinkat(int dirfd, const char *path, int flags)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    if (!path)
        return -1;
    return (flags & AT_REMOVEDIR) ? rmdir(path) : unlink(path);
}

int mkdirat(int dirfd, const char *path, mode_t mode)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    return path ? mkdir(path, mode) : -1;
}

int renameat(int fd1, const char *old, int fd2, const char *new)
{
    char buf1[PATH_MAX], buf2[PATH_MAX];

    old = at(fd1, old, buf1);
    if (!old)
        return -1;
    new = at(fd2, new, buf2);
    return new ? rename(old, new) : -1;
}

int linkat(int fd1, const char *old, int fd2, const char *new, int flags)
{
    char buf1[PATH_MAX], buf2[PATH_MAX];

    if (flags & AT_SYMLINK_FOLLOW) {
        errno = EINVAL;
        return -1;
    }
    old = at(fd1, old, buf1);
    if (!old)
        return -1;
    new = at(fd2, new, buf2);
    return new ? link(old, new) : -1;
}

int symlinkat(const char *target, int dirfd, const char *path)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    return path ? symlink(target, path) : -1;
}

ssize_t readlinkat(int dirfd, const char *path, char *link, size_t size)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    return path ? readlink(path, link, size) : -1;
}

static int is_symlink(const char *path)
{
    struct stat st;

    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}

int fchmodat(int dirfd, const char *path, mode_t mode, int flags)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    if (!path)
        return -1;
    if ((flags & AT_SYMLINK_NOFOLLOW) && is_symlink(path)) {
        errno = EOPNOTSUPP;
        return -1;
    }
    return chmod(path, mode);
}

int fchownat(int dirfd, const char *path, uid_t uid, gid_t gid, int flags)
{
    char buf[PATH_MAX];

    path = at(dirfd, path, buf);
    if (!path)
        return -1;
    return (flags & AT_SYMLINK_NOFOLLOW) ? lchown(path, uid, gid) : chown(path, uid, gid);
}

int utimensat(int dirfd, const char *path, const struct timespec ts[2], int flags)
{
    char buf[PATH_MAX];
    struct utimbuf ub;
    struct stat st;

    path = at(dirfd, path, buf);
    if (!path)
        return -1;
    /* The times of a symbolic link can't be set */
    if ((flags & AT_SYMLINK_NOFOLLOW) && is_symlink(path)) {
        errno = ENOSYS;
        return -1;
    }
    if (!ts || (ts[0].tv_nsec == UTIME_NOW && ts[1].tv_nsec == UTIME_NOW))
        return utime(path, NULL);
    if (stat(path, &st) < 0)
        return -1;
    ub.actime = ts[0].tv_nsec == UTIME_OMIT ? st.st_atime : ts[0].tv_sec;
    ub.modtime = ts[1].tv_nsec == UTIME_OMIT ? st.st_mtime : ts[1].tv_sec;
    if (ts[0].tv_nsec == UTIME_NOW || ts[1].tv_nsec == UTIME_NOW) {
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        if (ts[0].tv_nsec == UTIME_NOW)
            ub.actime = now.tv_sec;
        if (ts[1].tv_nsec == UTIME_NOW)
            ub.modtime = now.tv_sec;
    }
    return utime(path, &ub);
}

int futimens(int fd, const struct timespec ts[2])
{
    char path[FD_PATH_MAX];

    if (fcntl(fd, F_GETFD) < 0)
        return -1;
    snprintf(path, sizeof path, FD_PATH "%d", fd);
    return utimensat(AT_FDCWD, path, ts, 0);
}

static const struct timespec *to_timespec(const struct timeval tv[2], struct timespec ts[2])
{
    if (!tv)
        return NULL;
    for (int i = 0; i < 2; i++) {
        ts[i].tv_sec = tv[i].tv_sec;
        ts[i].tv_nsec = tv[i].tv_usec * 1000;
    }
    return ts;
}

int futimes(int fd, const struct timeval tv[2])
{
    struct timespec ts[2];

    return futimens(fd, to_timespec(tv, ts));
}

int lutimes(const char *path, const struct timeval tv[2])
{
    struct timespec ts[2];

    return utimensat(AT_FDCWD, path, to_timespec(tv, ts), AT_SYMLINK_NOFOLLOW);
}
