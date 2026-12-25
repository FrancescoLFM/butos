/* File descriptor system calls */

#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/file.h>
#include "../internal/syscall.h"

ssize_t read(int fd, void *buf, size_t n)
{
    return __sc3(SYS_read, fd, buf, n);
}

ssize_t write(int fd, const void *buf, size_t n)
{
    return __sc3(SYS_write, fd, buf, n);
}

ssize_t pread(int fd, void *buf, size_t n, off_t off)
{
    return __sc4(SYS_pread, fd, buf, n, off);
}

ssize_t pwrite(int fd, const void *buf, size_t n, off_t off)
{
    return __sc4(SYS_pwrite, fd, buf, n, off);
}

ssize_t readv(int fd, const struct iovec *iov, int cnt)
{
    return __sc3(SYS_readv, fd, iov, cnt);
}

ssize_t writev(int fd, const struct iovec *iov, int cnt)
{
    return __sc3(SYS_writev, fd, iov, cnt);
}

ssize_t preadv(int fd, const struct iovec *iov, int cnt, off_t off)
{
    ssize_t total = 0;
    int i;

    for (i = 0; i < cnt; i++) {
        ssize_t r = pread(fd, iov[i].iov_base, iov[i].iov_len, off + total);
        if (r < 0)
            return total ? total : -1;
        total += r;
        if ((size_t) r < iov[i].iov_len)
            break;
    }
    return total;
}

ssize_t pwritev(int fd, const struct iovec *iov, int cnt, off_t off)
{
    ssize_t total = 0;
    int i;

    for (i = 0; i < cnt; i++) {
        ssize_t r = pwrite(fd, iov[i].iov_base, iov[i].iov_len, off + total);
        if (r < 0)
            return total ? total : -1;
        total += r;
        if ((size_t) r < iov[i].iov_len)
            break;
    }
    return total;
}

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    return __sc3(SYS_open, path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    if (dirfd != AT_FDCWD && path[0] != '/') {
        errno = ENOSYS;
        return -1;
    }
    return __sc3(SYS_open, path, flags, mode);
}

int creat(const char *path, mode_t mode)
{
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

int close(int fd)
{
    return __sc1(SYS_close, fd);
}

off_t lseek(int fd, off_t off, int whence)
{
    return __sc3(SYS_lseek, fd, off, whence);
}

int dup(int fd)
{
    return __sc1(SYS_dup, fd);
}

int dup2(int fd, int fd2)
{
    return __sc2(SYS_dup2, fd, fd2);
}

int dup3(int fd, int fd2, int flags)
{
    if (fd == fd2) {
        errno = EINVAL;
        return -1;
    }
    if (dup2(fd, fd2) < 0)
        return -1;
    if (flags & O_CLOEXEC)
        fcntl(fd2, F_SETFD, FD_CLOEXEC);
    return fd2;
}

int pipe(int fds[2])
{
    return __sc1(SYS_pipe, fds);
}

int pipe2(int fds[2], int flags)
{
    if (pipe(fds) < 0)
        return -1;
    if (flags & O_CLOEXEC) {
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    }
    if (flags & O_NONBLOCK) {
        fcntl(fds[0], F_SETFL, O_NONBLOCK);
        fcntl(fds[1], F_SETFL, O_NONBLOCK | O_WRONLY);
    }
    return 0;
}

int fcntl(int fd, int cmd, ...)
{
    long arg;
    va_list ap;

    va_start(ap, cmd);
    arg = va_arg(ap, long);
    va_end(ap);
    if (cmd == F_GETLK) {
        /* No locking: report the region as unlocked */
        ((struct flock *) arg)->l_type = F_UNLCK;
        return 0;
    }
    if (cmd == F_SETLK || cmd == F_SETLKW)
        return 0;
    return __sc3(SYS_fcntl, fd, cmd, arg);
}

int flock(int fd, int op)
{
    struct stat st;
    (void) op;
    return fstat(fd, &st);
}

int lockf(int fd, int cmd, off_t len)
{
    struct stat st;
    (void) cmd;
    (void) len;
    return fstat(fd, &st);
}

int ioctl(int fd, int req, ...)
{
    long arg;
    va_list ap;

    va_start(ap, req);
    arg = va_arg(ap, long);
    va_end(ap);
    return __sc3(SYS_ioctl, fd, req, arg);
}

int fsync(int fd)
{
    return __sc1(SYS_fsync, fd);
}

int fdatasync(int fd)
{
    return fsync(fd);
}

void sync(void)
{
    __syscall0(SYS_sync);
}

int ftruncate(int fd, off_t len)
{
    return __sc2(SYS_ftruncate, fd, len);
}

int fstat(int fd, struct stat *st)
{
    return __sc2(SYS_fstat, fd, st);
}

int fchmod(int fd, mode_t mode)
{
    return __sc2(SYS_fchmod, fd, mode);
}

int fchown(int fd, uid_t uid, gid_t gid)
{
    struct stat st;

    if (fstat(fd, &st) < 0)
        return -1;
    if (uid != (uid_t) -1 && uid != st.st_uid) {
        errno = EPERM;
        return -1;
    }
    if (gid != (gid_t) -1 && gid != st.st_gid) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

int fchdir(int fd)
{
    return __sc1(SYS_fchdir, fd);
}

int fstatvfs(int fd, struct statvfs *buf)
{
    return __sc2(SYS_fstatvfs, fd, buf);
}

ssize_t getdents(int fd, void *buf, size_t n)
{
    return __sc3(SYS_getdents, fd, buf, n);
}

int posix_fadvise(int fd, off_t off, off_t len, int advice)
{
    (void) fd;
    (void) off;
    (void) len;
    (void) advice;
    return 0;
}

int posix_fallocate(int fd, off_t off, off_t len)
{
    struct stat st;

    if (fstat(fd, &st) < 0)
        return errno;
    if (off + len > st.st_size && ftruncate(fd, off + len) < 0)
        return errno;
    return 0;
}
