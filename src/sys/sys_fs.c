#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/signal.h>
#include <fs/vfs.h>
#include <fs/inotify.h>
#include <fs/pipe.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>
#include <butos/ioctl.h>
#include <butos/mount.h>
#include <arch/pit.h>

/* Largest kernel bounce buffer for one read/write step */
#define IO_CHUNK        (64 * 1024)
#define IOV_MAX         1024
/* Status flags kept in the open file description */
#define FILE_STATUS     (O_ACCMODE | O_APPEND | O_NONBLOCK | O_SYNC)

/* Copies a user path into a new kernel buffer (PATH_MAX, freed by the caller) */
static int user_path(const char *upath, char **out)
{
    char *buf = kalloc(PATH_MAX);
    long len;

    if (buf == NULL)
        return -ENOMEM;
    len = strncpy_from_user(buf, upath, PATH_MAX);
    if (len < 0 || len == 0) {
        kfree(buf);
        return len < 0 ? (int) len : -ENOENT;
    }
    *out = buf;

    return 0;
}

long sys_open(const char *upath, int flags, mode_t mode)
{
    struct file *f;
    char *path;
    int err, fd;

    err = user_path(upath, &path);
    if (err)
        return err;
    err = vfs_open(path, flags, mode & ~current->umask, &f);
    kfree(path);
    if (err)
        return err;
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
    /* A datagram must not be split among the buffers */
    if (S_ISSOCK(f->mode)) {
        total = write ? sock_writev(f, iov, count) : sock_readv(f, iov, count);
        kfree(iov);
        return total;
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
        /* No advisory locking: every lock is granted */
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

    int on;

    if (f == NULL)
        return -EBADF;
    switch (request) {
    case FIONBIO:
        if (copy_from_user(&on, (void *) arg, sizeof(on)))
            return -EFAULT;
        f->flags = on ? (f->flags | O_NONBLOCK) : (f->flags & ~O_NONBLOCK);
        return 0;
    case FIOCLEX:
    case FIONCLEX:
        current->fds.cloexec[fd] = request == FIOCLEX;
        return 0;
    default:
        break;
    }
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

static long do_stat(const char *upath, void *ust, int follow)
{
    struct stat st;
    char *path;
    int err;

    err = user_path(upath, &path);
    if (err)
        return err;
    err = vfs_stat(path, &st, follow);
    kfree(path);
    if (err)
        return err;

    return copy_to_user(ust, &st, sizeof(st)) ? -EFAULT : 0;
}

long sys_stat(const char *upath, void *ust)
{
    return do_stat(upath, ust, 1);
}

long sys_lstat(const char *upath, void *ust)
{
    return do_stat(upath, ust, 0);
}

long sys_fstat(int fd, void *ust)
{
    struct file *f = fd_get(fd);
    struct stat st;
    int err;

    if (f == NULL)
        return -EBADF;
    memset(&st, 0, sizeof(st));
    if (f->ops->stat == NULL) {
        st.st_mode = f->mode;
        st.st_nlink = 1;
        st.st_blksize = 512;
    } else {
        err = f->ops->stat(f, &st);
        if (err)
            return err;
    }

    return copy_to_user(ust, &st, sizeof(st)) ? -EFAULT : 0;
}

/* One path argument: copies it and calls fn */
static long with_path(const char *upath, int (*fn)(const char *))
{
    char *path;
    int err = user_path(upath, &path);

    if (err)
        return err;
    err = fn(path);
    kfree(path);

    return err;
}

/* Two path arguments */
static long with_paths(const char *ua, const char *ub, int (*fn)(const char *, const char *))
{
    char *a, *b;
    int err = user_path(ua, &a);

    if (err)
        return err;
    err = user_path(ub, &b);
    if (err) {
        kfree(a);
        return err;
    }
    err = fn(a, b);
    kfree(a);
    kfree(b);

    return err;
}

long sys_access(const char *upath, int mode)
{
    char *path;
    int err;

    if (mode & ~(R_OK | W_OK | X_OK))
        return -EINVAL;
    err = user_path(upath, &path);
    if (err)
        return err;
    err = vfs_access(path, mode);
    kfree(path);

    return err;
}

long sys_unlink(const char *upath)
{
    return with_path(upath, vfs_unlink);
}

long sys_mkdir(const char *upath, mode_t mode)
{
    char *path;
    int err = user_path(upath, &path);

    if (err)
        return err;
    err = vfs_mkdir(path, mode & ~current->umask & 07777);
    kfree(path);

    return err;
}

long sys_rmdir(const char *upath)
{
    return with_path(upath, vfs_rmdir);
}

long sys_rename(const char *ufrom, const char *uto)
{
    return with_paths(ufrom, uto, vfs_rename);
}

long sys_link(const char *ufrom, const char *uto)
{
    return with_paths(ufrom, uto, vfs_link);
}

long sys_symlink(const char *utarget, const char *upath)
{
    return with_paths(utarget, upath, vfs_symlink);
}

long sys_truncate(const char *upath, off_t length)
{
    char *path;
    int err;

    if (length < 0)
        return -EINVAL;
    err = user_path(upath, &path);
    if (err)
        return err;
    err = vfs_truncate(path, length);
    kfree(path);

    return err;
}

long sys_ftruncate(int fd, off_t length)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;
    if (length < 0)
        return -EINVAL;
    if ((f->flags & O_ACCMODE) == O_RDONLY)
        return -EBADF;
    if (f->ops->truncate == NULL)
        return -EINVAL;

    return f->ops->truncate(f, length);
}

long sys_chdir(const char *upath)
{
    return with_path(upath, vfs_chdir);
}

long sys_fchdir(int fd)
{
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;

    return vfs_fchdir(f);
}

long sys_getcwd(char *ubuf, size_t size)
{
    char *buf = kalloc(PATH_MAX);
    int len;

    if (buf == NULL)
        return -ENOMEM;
    len = vfs_getcwd(buf, PATH_MAX);
    if (len > 0 && (size_t) len > size)
        len = -ERANGE;
    if (len > 0 && copy_to_user(ubuf, buf, (size_t) len))
        len = -EFAULT;
    kfree(buf);

    return len;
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

long sys_chmod(const char *upath, mode_t mode)
{
    struct vattr va = { .mask = VA_MODE, .mode = mode & 07777 };
    char *path;
    int err = user_path(upath, &path);

    if (err)
        return err;
    err = vfs_setattr(path, &va, 1);
    kfree(path);

    return err;
}

long sys_fchmod(int fd, mode_t mode)
{
    struct vattr va = { .mask = VA_MODE, .mode = mode & 07777 };
    struct file *f = fd_get(fd);
    int err;

    if (f == NULL)
        return -EBADF;
    if (f->vnode == NULL)
        return -EINVAL;

    err = vfs_fsetattr(f->vnode, &va);
    if (!err)
        inotify_file(f, IN_ATTRIB);

    return err;
}

long sys_utime(const char *upath, const void *utimes)
{
    struct vattr va = { .mask = VA_ATIME | VA_MTIME };
    struct utimbuf times;
    char *path;
    int err;

    if (utimes != NULL) {
        if (copy_from_user(&times, utimes, sizeof(times)))
            return -EFAULT;
        va.atime = (uint32_t) times.actime;
        va.mtime = (uint32_t) times.modtime;
    } else {
        va.mask |= VA_NOW;
        va.atime = va.mtime = time_now();
    }
    err = user_path(upath, &path);
    if (err)
        return err;
    err = vfs_setattr(path, &va, 1);
    kfree(path);

    return err;
}

static long do_chown(const char *upath, uid_t uid, gid_t gid, int follow)
{
    struct vattr va = { .mask = VA_OWNER, .uid = uid, .gid = gid };
    char *path;
    int err = user_path(upath, &path);

    if (err)
        return err;
    err = vfs_setattr(path, &va, follow);
    kfree(path);

    return err;
}

long sys_chown(const char *upath, uid_t uid, gid_t gid)
{
    return do_chown(upath, uid, gid, 1);
}

long sys_lchown(const char *upath, uid_t uid, gid_t gid)
{
    return do_chown(upath, uid, gid, 0);
}

long sys_fchown(int fd, uid_t uid, gid_t gid)
{
    struct vattr va = { .mask = VA_OWNER, .uid = uid, .gid = gid };
    struct file *f = fd_get(fd);
    int err;

    if (f == NULL)
        return -EBADF;
    if (f->vnode == NULL)
        return -EINVAL;

    err = vfs_fsetattr(f->vnode, &va);
    if (!err)
        inotify_file(f, IN_ATTRIB);

    return err;
}

long sys_readlink(const char *upath, char *ubuf, size_t size)
{
    char *path, *buf;
    int len;

    if ((long) size <= 0)
        return -EINVAL;
    len = user_path(upath, &path);
    if (len)
        return len;
    buf = kalloc(PATH_MAX);
    if (buf == NULL) {
        kfree(path);
        return -ENOMEM;
    }
    len = vfs_readlink(path, buf, MIN(size, (size_t) PATH_MAX));
    if (len > 0 && copy_to_user(ubuf, buf, (size_t) len))
        len = -EFAULT;
    kfree(buf);
    kfree(path);

    return len;
}

long sys_statvfs(const char *upath, void *ubuf)
{
    struct statvfs st;
    char *path;
    int err = user_path(upath, &path);

    if (err)
        return err;
    err = vfs_statvfs(path, &st);
    kfree(path);
    if (err)
        return err;

    return copy_to_user(ubuf, &st, sizeof(st)) ? -EFAULT : 0;
}

long sys_fstatvfs(int fd, void *ubuf)
{
    struct file *f = fd_get(fd);
    struct statvfs st;
    int err;

    if (f == NULL)
        return -EBADF;
    if (f->vnode == NULL)
        return -ENOSYS;
    err = vfs_vstatvfs(f->vnode, &st);
    if (err)
        return err;

    return copy_to_user(ubuf, &st, sizeof(st)) ? -EFAULT : 0;
}

long sys_mount(const char *usource, const char *utarget, const char *ufstype, unsigned long flags,
               const void *data)
{
    char *source = NULL, *target = NULL, fstype[16];
    long len;
    int err;

    (void) data;
    if (!is_root())
        return -EPERM;
    len = strncpy_from_user(fstype, ufstype, sizeof(fstype));
    if (len < 0)
        return len == -ENAMETOOLONG ? -ENODEV : len;
    if (usource != NULL) {
        err = user_path(usource, &source);
        if (err)
            return err;
    }
    err = user_path(utarget, &target);
    if (!err)
        err = vfs_mount(source != NULL ? source : "none", target, fstype, (int) (flags & (MS_RDONLY | MS_NOSUID)), NULL);
    kfree(source);
    kfree(target);

    return err;
}

long sys_umount(const char *utarget)
{
    return is_root() ? with_path(utarget, vfs_umount) : -EPERM;
}

long sys_inotify_init1(int flags)
{
    return inotify_create(flags);
}

long sys_inotify_add_watch(int fd, const char *upath, unsigned int mask)
{
    struct file *f = fd_get(fd);
    char *path;
    int r;

    if (f == NULL)
        return -EBADF;
    r = user_path(upath, &path);
    if (r)
        return r;
    r = vfs_watch(f, path, mask);
    kfree(path);

    return r;
}

long sys_inotify_rm_watch(int fd, int wd)
{
    struct file *f = fd_get(fd);

    return f != NULL ? inotify_unwatch(f, wd) : -EBADF;
}
