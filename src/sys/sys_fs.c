#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/signal.h>
#include <fs/vfs.h>
#include <fs/pipe.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>

/* Largest kernel bounce buffer for one read/write step */
#define IO_CHUNK        (64 * 1024)
#define IOV_MAX         1024
/* Status flags kept in the open file description */
#define FILE_STATUS     (O_ACCMODE | O_APPEND | O_NONBLOCK | O_SYNC)

/* Copies a user path and makes it absolute against the working directory */
static int user_path(const char *upath, char *abs)
{
    char tmp[PATH_MAX];
    long len = strncpy_from_user(tmp, upath, sizeof(tmp));

    if (len < 0)
        return (int) len;
    if (len == 0)
        return -ENOENT;
    if (path_resolve(current->cwd, tmp, abs, PATH_MAX))
        return -ENAMETOOLONG;

    return 0;
}

long sys_open(const char *upath, int flags, mode_t mode)
{
    char path[PATH_MAX];
    struct file *f;
    int err, fd;

    err = user_path(upath, path);
    if (err)
        return err;
    err = vfs_open(path, flags, mode & ~current->umask, &f);
    if (err)
        return err;
    f->flags = flags & FILE_STATUS;
    fd = fd_install(current, f, 0, flags & O_CLOEXEC);
    if (fd < 0)
        file_put(f);

    return fd;
}

long sys_close(int fd)
{
    return fd_close(current, fd);
}

static ssize_t do_read(struct file *f, uint8_t *ubuf, size_t count, off_t *pos)
{
    size_t total = 0, chunk = MIN(count, IO_CHUNK);
    uint8_t *kbuf;
    ssize_t ret = 0;

    if (count == 0)
        return 0;
    if (!user_range_ok(ubuf, count))
        return -EFAULT;
    kbuf = kalloc(chunk);
    if (kbuf == NULL)
        return -ENOMEM;
    while (total < count) {
        size_t n = MIN(count - total, chunk);
        ssize_t r = f->ops->read(f, kbuf, n, pos);

        if (r < 0) {
            ret = r;
            break;
        }
        if (r == 0)
            break;
        if (copy_to_user(ubuf + total, kbuf, (size_t) r)) {
            ret = -EFAULT;
            break;
        }
        total += (size_t) r;
        /* Only regular files are read until the request is satisfied */
        if ((size_t) r < n || !S_ISREG(f->mode))
            break;
    }
    kfree(kbuf);

    return total ? (ssize_t) total : ret;
}

static ssize_t do_write(struct file *f, const uint8_t *ubuf, size_t count, off_t *pos)
{
    size_t total = 0, chunk = MIN(count, IO_CHUNK);
    uint8_t *kbuf;
    ssize_t ret = 0;

    if (count == 0)
        return 0;
    if (!user_range_ok(ubuf, count))
        return -EFAULT;
    kbuf = kalloc(chunk);
    if (kbuf == NULL)
        return -ENOMEM;
    while (total < count) {
        size_t n = MIN(count - total, chunk);
        ssize_t r;

        if (copy_from_user(kbuf, ubuf + total, n)) {
            ret = -EFAULT;
            break;
        }
        r = f->ops->write(f, kbuf, n, pos);
        if (r < 0) {
            ret = r;
            break;
        }
        total += (size_t) r;
        if ((size_t) r < n)
            break;
    }
    kfree(kbuf);

    return total ? (ssize_t) total : ret;
}

static struct file *readable(int fd, long *err)
{
    struct file *f = fd_get(fd);

    *err = 0;
    if (f == NULL || (f->flags & O_ACCMODE) == O_WRONLY)
        *err = -EBADF;
    else if (f->ops->read == NULL)
        *err = S_ISDIR(f->mode) ? -EISDIR : -EINVAL;

    return *err ? NULL : f;
}

static struct file *writable(int fd, long *err)
{
    struct file *f = fd_get(fd);

    *err = 0;
    if (f == NULL || (f->flags & O_ACCMODE) == O_RDONLY)
        *err = -EBADF;
    else if (f->ops->write == NULL)
        *err = -EINVAL;

    return *err ? NULL : f;
}

long sys_read(int fd, void *buf, size_t count)
{
    long err;
    struct file *f = readable(fd, &err);

    if (f == NULL)
        return err;

    return do_read(f, buf, count, &f->offset);
}

long sys_write(int fd, const void *buf, size_t count)
{
    long err;
    struct file *f = writable(fd, &err);

    if (f == NULL)
        return err;

    return do_write(f, buf, count, &f->offset);
}

long sys_pread(int fd, void *buf, size_t count, off_t offset)
{
    long err;
    struct file *f = readable(fd, &err);

    if (f == NULL)
        return err;
    if (!file_seekable(f))
        return -ESPIPE;
    if (offset < 0)
        return -EINVAL;

    return do_read(f, buf, count, &offset);
}

long sys_pwrite(int fd, const void *buf, size_t count, off_t offset)
{
    long err;
    struct file *f = writable(fd, &err);

    if (f == NULL)
        return err;
    if (!file_seekable(f))
        return -ESPIPE;
    if (offset < 0)
        return -EINVAL;

    return do_write(f, buf, count, &offset);
}

static long do_iov(int fd, const void *uiov, int count, int write)
{
    struct iovec *iov;
    struct file *f;
    long err, total = 0;

    f = write ? writable(fd, &err) : readable(fd, &err);
    if (f == NULL)
        return err;
    if (count < 0 || count > IOV_MAX)
        return -EINVAL;
    if (count == 0)
        return 0;
    iov = kalloc(sizeof(*iov) * (size_t) count);
    if (iov == NULL)
        return -ENOMEM;
    if (copy_from_user(iov, uiov, sizeof(*iov) * (size_t) count)) {
        kfree(iov);
        return -EFAULT;
    }
    for (int i = 0; i < count; i++) {
        ssize_t r;

        if (iov[i].iov_len == 0)
            continue;
        r = write ? do_write(f, iov[i].iov_base, iov[i].iov_len, &f->offset)
                  : do_read(f, iov[i].iov_base, iov[i].iov_len, &f->offset);
        if (r < 0) {
            if (total == 0)
                total = r;
            break;
        }
        total += r;
        if ((size_t) r < iov[i].iov_len)
            break;
    }
    kfree(iov);

    return total;
}

long sys_readv(int fd, const void *iov, int count)
{
    return do_iov(fd, iov, count, 0);
}

long sys_writev(int fd, const void *iov, int count)
{
    return do_iov(fd, iov, count, 1);
}

long sys_lseek(int fd, off_t offset, int whence)
{
    struct file *f = fd_get(fd);
    struct stat st;
    off_t base;
    int err;

    if (f == NULL)
        return -EBADF;
    if (!file_seekable(f))
        return -ESPIPE;
    switch (whence) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = f->offset;
        break;
    case SEEK_END:
        err = f->ops->stat(f, &st);
        if (err)
            return err;
        base = st.st_size;
        break;
    default:
        return -EINVAL;
    }
    if (base + offset < 0 || (offset > 0 && base + offset < base))
        return -EINVAL;
    f->offset = base + offset;

    return f->offset;
}

long sys_dup(int fd)
{
    struct file *f = fd_get(fd);
    int newfd;

    if (f == NULL)
        return -EBADF;
    newfd = fd_install(current, file_get(f), 0, 0);
    if (newfd < 0)
        file_put(f);

    return newfd;
}

long sys_dup2(int oldfd, int newfd)
{
    struct file *f = fd_get(oldfd);

    if (f == NULL || newfd < 0 || newfd >= OPEN_MAX)
        return -EBADF;
    if (oldfd == newfd)
        return newfd;
    file_get(f);
    if (current->fds.files[newfd] != NULL)
        fd_close(current, newfd);
    current->fds.files[newfd] = f;
    current->fds.cloexec[newfd] = 0;

    return newfd;
}

long sys_fcntl(int fd, int cmd, unsigned long arg)
{
    struct file *f = fd_get(fd);
    int newfd;

    if (f == NULL)
        return -EBADF;
    switch (cmd) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        if ((long) arg < 0 || arg >= OPEN_MAX)
            return -EINVAL;
        newfd = fd_install(current, file_get(f), (int) arg, cmd == F_DUPFD_CLOEXEC);
        if (newfd < 0)
            file_put(f);
        return newfd;
    case F_GETFD:
        return current->fds.cloexec[fd] ? FD_CLOEXEC : 0;
    case F_SETFD:
        current->fds.cloexec[fd] = (arg & FD_CLOEXEC) != 0;
        return 0;
    case F_GETFL:
        return f->flags;
    case F_SETFL:
        f->flags = (f->flags & ~(O_APPEND | O_NONBLOCK)) | (int) (arg & (O_APPEND | O_NONBLOCK));
        return 0;
    case F_GETLK:
    case F_SETLK:
    case F_SETLKW:
        /* Single user, no advisory locking: every lock is granted */
        return 0;
    default:
        return -EINVAL;
    }
}

long sys_pipe(int *ufds)
{
    struct file *ends[2];
    int fds[2];
    int err;

    if (!user_range_ok(ufds, sizeof(fds)))
        return -EFAULT;
    err = pipe_create(ends, 0);
    if (err)
        return err;
    fds[0] = fd_install(current, ends[0], 0, 0);
    if (fds[0] < 0) {
        file_put(ends[0]);
        file_put(ends[1]);
        return fds[0];
    }
    fds[1] = fd_install(current, ends[1], 0, 0);
    if (fds[1] < 0) {
        fd_close(current, fds[0]);
        file_put(ends[1]);
        return fds[1];
    }
    if (copy_to_user(ufds, fds, sizeof(fds))) {
        fd_close(current, fds[0]);
        fd_close(current, fds[1]);
        return -EFAULT;
    }

    return 0;
}

long sys_ioctl(int fd, unsigned long request, unsigned long arg)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;
    if (f->ops->ioctl == NULL)
        return -ENOTTY;

    return f->ops->ioctl(f, request, arg);
}

long sys_getdents(int fd, void *ubuf, size_t size)
{
    struct file *f = fd_get(fd);
    void *kbuf;
    int n;

    if (f == NULL)
        return -EBADF;
    if (f->ops->getdents == NULL)
        return -ENOTDIR;
    if (!user_range_ok(ubuf, size))
        return -EFAULT;
    size = MIN(size, IO_CHUNK);
    kbuf = kalloc(size ? size : 1);
    if (kbuf == NULL)
        return -ENOMEM;
    n = f->ops->getdents(f, kbuf, size);
    if (n > 0 && copy_to_user(ubuf, kbuf, (size_t) n))
        n = -EFAULT;
    kfree(kbuf);

    return n;
}

long sys_stat(const char *upath, void *ust)
{
    char path[PATH_MAX];
    struct stat st;
    int err;

    err = user_path(upath, path);
    if (err)
        return err;
    err = vfs_stat(path, &st);
    if (err)
        return err;

    return copy_to_user(ust, &st, sizeof(st));
}

long sys_fstat(int fd, void *ust)
{
    struct file *f = fd_get(fd);
    struct stat st;
    int err;

    if (f == NULL)
        return -EBADF;
    err = f->ops->stat(f, &st);
    if (err)
        return err;

    return copy_to_user(ust, &st, sizeof(st));
}

long sys_access(const char *upath, int mode)
{
    char path[PATH_MAX];
    struct stat st;
    int err;

    if (mode & ~(R_OK | W_OK | X_OK))
        return -EINVAL;
    err = user_path(upath, path);
    if (err)
        return err;
    err = vfs_stat(path, &st);
    if (err)
        return err;
    if ((mode & W_OK) && !(st.st_mode & 0222))
        return -EACCES;
    if ((mode & X_OK) && !(st.st_mode & 0111))
        return -EACCES;

    return 0;
}

long sys_unlink(const char *upath)
{
    char path[PATH_MAX];
    int err = user_path(upath, path);

    return err ? err : vfs_unlink(path);
}

long sys_mkdir(const char *upath, mode_t mode)
{
    char path[PATH_MAX];
    int err = user_path(upath, path);

    return err ? err : vfs_mkdir(path, mode & ~current->umask);
}

long sys_rmdir(const char *upath)
{
    char path[PATH_MAX];
    int err = user_path(upath, path);

    return err ? err : vfs_rmdir(path);
}

long sys_rename(const char *ufrom, const char *uto)
{
    char from[PATH_MAX], to[PATH_MAX];
    int err = user_path(ufrom, from);

    if (!err)
        err = user_path(uto, to);

    return err ? err : vfs_rename(from, to);
}

long sys_truncate(const char *upath, off_t length)
{
    char path[PATH_MAX];
    int err = user_path(upath, path);

    return err ? err : vfs_truncate(path, length);
}

long sys_ftruncate(int fd, off_t length)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;
    if (f->ops->truncate == NULL || (f->flags & O_ACCMODE) == O_RDONLY)
        return -EINVAL;
    if (length < 0)
        return -EINVAL;

    return f->ops->truncate(f, length);
}

long sys_chdir(const char *upath)
{
    char path[PATH_MAX];
    struct stat st;
    int err;

    err = user_path(upath, path);
    if (err)
        return err;
    err = vfs_stat(path, &st);
    if (err)
        return err;
    if (!S_ISDIR(st.st_mode))
        return -ENOTDIR;
    strcpy(current->cwd, path);

    return 0;
}

long sys_fchdir(int fd)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;
    if (!S_ISDIR(f->mode) || f->path == NULL)
        return -ENOTDIR;
    strncpy(current->cwd, f->path, PATH_MAX - 1);
    current->cwd[PATH_MAX - 1] = '\0';

    return 0;
}

long sys_getcwd(char *ubuf, size_t size)
{
    size_t len = strlen(current->cwd) + 1;

    if (size < len)
        return -ERANGE;
    if (copy_to_user(ubuf, current->cwd, len))
        return -EFAULT;

    return (long) len;
}

long sys_fsync(int fd)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;

    return f->ops->fsync != NULL ? f->ops->fsync(f) : 0;
}

long sys_sync(void)
{
    vfs_sync();
    return 0;
}

long sys_umask(mode_t mask)
{
    mode_t old = current->umask;

    current->umask = mask & 0777;

    return (long) old;
}

/* FAT has no owners or permission bits: these only check that the file exists */
static long path_exists(const char *upath)
{
    char path[PATH_MAX];
    struct stat st;
    int err = user_path(upath, path);

    return err ? err : vfs_stat(path, &st);
}

long sys_chmod(const char *upath, mode_t mode)
{
    (void) mode;
    return path_exists(upath);
}

long sys_fchmod(int fd, mode_t mode)
{
    (void) mode;
    return fd_get(fd) != NULL ? 0 : -EBADF;
}

long sys_utime(const char *upath, const void *times)
{
    (void) times;
    return path_exists(upath);
}

long sys_chown(const char *upath, unsigned int uid, unsigned int gid)
{
    long err = path_exists(upath);

    if (err)
        return err;

    return (uid == 0 || uid == (unsigned int) -1) && (gid == 0 || gid == (unsigned int) -1) ? 0 : -EPERM;
}

long sys_readlink(const char *upath, char *buf, size_t size)
{
    long err = path_exists(upath);

    (void) buf;
    (void) size;
    /* There are no symbolic links */
    return err ? err : -EINVAL;
}

long sys_link(const char *from, const char *to)
{
    (void) from;
    (void) to;
    return -EPERM;
}
