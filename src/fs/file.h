#ifndef FS_FILE_H
#define FS_FILE_H

#include <include/def.h>
#include <butos/stat.h>
#include <butos/fcntl.h>

/*
 * Open file descriptions and per-process descriptor tables.
 *
 * A struct file is shared by every descriptor dup'ed from it (dup, dup2,
 * fcntl F_DUPFD, fork) and holds the offset and status flags. What it refers
 * to is behind file_ops: files and directories of a filesystem (the generic
 * vnode ops of fs/vfs.c), ttys and other devices (devfs replaces the ops when
 * it opens them), pipes. Ops receive and fill kernel buffers only; the
 * system call layer copies from/to user memory.
 */

#define OPEN_MAX    256

struct file;
struct stat;

struct file_ops {
    /* Transfer at *pos (updated) for seekable files; pipes and ttys ignore it.
       Return bytes or -errno; may block (and return -EINTR / -ERESTARTSYS) */
    ssize_t (*read)(struct file *f, void *buf, size_t n, off_t *pos);
    ssize_t (*write)(struct file *f, const void *buf, size_t n, off_t *pos);
    /* arg is a user pointer or value: the op copies it itself */
    int (*ioctl)(struct file *f, unsigned long request, unsigned long arg);
    /* Ready events among POLLIN/POLLOUT/POLLHUP/POLLERR, without blocking */
    int (*poll)(struct file *f, int events);
    /* Fills buf with struct butos_dirent records starting at f->offset (advanced),
       returns bytes, 0 at the end, -EINVAL if not even one record fits */
    int (*getdents)(struct file *f, void *buf, size_t n);
    int (*stat)(struct file *f, struct stat *st);
    int (*truncate)(struct file *f, off_t length);
    int (*fsync)(struct file *f);
    /* Devices with memory of their own: physical address (page aligned) of the len bytes at
       off, mapped shared into the process. Without it only regular files can be mapped */
    int (*mmap)(struct file *f, off_t off, size_t len, uintptr_t *phys);
    /* Last reference dropped */
    void (*close)(struct file *f);
};

struct vnode;

struct file {
    int refcount;
    int flags;              /* O_ACCMODE | O_APPEND | O_NONBLOCK ... */
    off_t offset;
    mode_t mode;            /* S_IFMT type and permission bits */
    const struct file_ops *ops;
    void *priv;
    char *path;             /* path it was opened with, NULL if none */
    struct vnode *vnode;    /* file of a filesystem (referenced), NULL for pipes */
    uint32_t unwatched;     /* inotify.c: state of the watches in which nobody watched it */
};

struct fdtable {
    struct file *files[OPEN_MAX];
    uint8_t cloexec[OPEN_MAX];
};

struct process;

/* New description with one reference; path is copied (may be NULL) */
struct file *file_alloc(const struct file_ops *ops, int flags, mode_t mode, void *priv, const char *path);
struct file *file_get(struct file *f);
void file_put(struct file *f);
/* Whether lseek works on it (regular files, directories, block devices, devices with memory) */
int file_seekable(struct file *f);

/* Lowest free descriptor >= minfd of p bound to f (takes the reference), or -EMFILE */
int fd_install(struct process *p, struct file *f, int minfd, int cloexec);
/* Description behind fd of the running process, NULL if not open. It can be used until the end of
   the system call, also after a sleep in which another thread closes fd */
struct file *fd_get(int fd);
/* The same, only until the next sleep */
struct file *fd_peek(int fd);
/* End of the system call: drops what fd_get has kept open */
void fd_drop_held(void);
int fd_close(struct process *p, int fd);
void fd_close_all(struct process *p);
void fd_close_on_exec(struct process *p);
/* dst gets a reference to every description of src (fork) */
void fd_clone(struct process *dst, struct process *src);

#endif
