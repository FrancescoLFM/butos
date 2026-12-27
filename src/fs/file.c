#include <fs/file.h>
#include <fs/vfs.h>
#include <proc/proc.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>

struct file *file_alloc(const struct file_ops *ops, int flags, mode_t mode, void *priv, const char *path)
{
    struct file *f = kcalloc(1, sizeof(*f));

    if (f == NULL)
        return NULL;
    if (path != NULL) {
        f->path = strdup(path);
        if (f->path == NULL) {
            kfree(f);
            return NULL;
        }
    }
    f->refcount = 1;
    f->flags = flags;
    f->mode = mode;
    f->ops = ops;
    f->priv = priv;

    return f;
}

struct file *file_get(struct file *f)
{
    f->refcount++;
    return f;
}

void file_put(struct file *f)
{
    if (f == NULL || --f->refcount > 0)
        return;
    if (f->ops->close != NULL)
        f->ops->close(f);
    if (f->vnode != NULL)
        vnode_put(f->vnode);
    kfree(f->path);
    kfree(f);
}

int file_seekable(struct file *f)
{
    return S_ISREG(f->mode) || S_ISDIR(f->mode) || S_ISBLK(f->mode) || S_ISLNK(f->mode) ||
           f->ops->mmap != NULL;
}

int fd_install(struct process *p, struct file *f, int minfd, int cloexec)
{
    for (int fd = minfd < 0 ? 0 : minfd; fd < OPEN_MAX; fd++) {
        if (p->fds.files[fd] == NULL) {
            p->fds.files[fd] = f;
            p->fds.cloexec[fd] = (uint8_t) (cloexec != 0);
            return fd;
        }
    }

    return -EMFILE;
}

struct file *fd_peek(int fd)
{
    if (fd < 0 || fd >= OPEN_MAX)
        return NULL;

    return current->fds.files[fd];
}

struct file *fd_get(int fd)
{
    struct file *f = fd_peek(fd);
    struct thread *t = current_thread;

    if (f == NULL || current->nthreads == 1)
        return f;
    if (t->nheld == t->held_max) {
        struct file **held = krealloc(t->held, (size_t) (t->held_max + 4) * sizeof(*held));

        if (held == NULL)
            return NULL;
        t->held = held;
        t->held_max += 4;
    }
    t->held[t->nheld++] = file_get(f);

    return f;
}

void fd_drop_held(void)
{
    struct thread *t = current_thread;

    while (t->nheld > 0)
        file_put(t->held[--t->nheld]);
}

int fd_close(struct process *p, int fd)
{
    struct file *f;

    if (fd < 0 || fd >= OPEN_MAX || p->fds.files[fd] == NULL)
        return -EBADF;
    f = p->fds.files[fd];
    p->fds.files[fd] = NULL;
    p->fds.cloexec[fd] = 0;
    file_put(f);

    return 0;
}

void fd_close_all(struct process *p)
{
    for (int fd = 0; fd < OPEN_MAX; fd++)
        if (p->fds.files[fd] != NULL)
            fd_close(p, fd);
}

void fd_close_on_exec(struct process *p)
{
    for (int fd = 0; fd < OPEN_MAX; fd++)
        if (p->fds.files[fd] != NULL && p->fds.cloexec[fd])
            fd_close(p, fd);
}

void fd_clone(struct process *dst, struct process *src)
{
    for (int fd = 0; fd < OPEN_MAX; fd++) {
        dst->fds.files[fd] = src->fds.files[fd] ? file_get(src->fds.files[fd]) : NULL;
        dst->fds.cloexec[fd] = src->fds.cloexec[fd];
    }
}
