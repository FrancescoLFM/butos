#include <fs/inotify.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <mm/kheap.h>
#include <arch/uaccess.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

/* In the whole system, and events waiting in an instance */
#define WATCHES_MAX     8192
#define EVENTS_MAX      4096
/* What a watch can ask for */
#define WATCH_BITS      (IN_ALL_EVENTS | IN_ONESHOT)

struct event {
    struct event *next;
    struct inotify_event ev;    /* followed by the name */
};

struct instance {
    struct inotify_watch *watches;
    int last_wd;
    struct event *head, *tail;
    int nevents;
    struct wait_queue wait;
};

struct inotify_watch {
    struct instance *in;
    struct inotify_watch *next;         /* of the instance */
    struct vnode *vnode;                /* referenced */
    struct inotify_watch *vnode_next;   /* of the vnode */
    struct inotify_watch *all_next, *all_prev;
    int wd;
    uint32_t mask;
};

static struct inotify_watch *all;
static int nwatches;
/* Changes when a file that nobody watches may no longer be so: see file->unwatched */
static uint32_t generation = 1;

static const struct file_ops inotify_ops;

static void queue(struct instance *in, int wd, uint32_t mask, uint32_t cookie, const char *name)
{
    size_t len = name != NULL ? ALIGN_UP(strlen(name) + 1, 16) : 0;
    struct event *e, *last = in->tail;

    /* Many writes in a row are one event */
    if (last != NULL && last->ev.wd == wd && last->ev.mask == mask && last->ev.cookie == cookie &&
        last->ev.len == len && (len == 0 || !strcmp(last->ev.name, name)))
        return;
    if (in->nevents > EVENTS_MAX)
        return;
    if (in->nevents == EVENTS_MAX) {
        wd = -1;
        mask = IN_Q_OVERFLOW;
        cookie = 0;
        len = 0;
    }
    e = kcalloc(1, sizeof(*e) + len);
    if (e == NULL)
        return;
    e->ev.wd = wd;
    e->ev.mask = mask;
    e->ev.cookie = cookie;
    e->ev.len = len;
    if (len > 0)
        strcpy(e->ev.name, name);
    if (last != NULL)
        last->next = e;
    else
        in->head = e;
    in->tail = e;
    in->nevents++;
    wake_up(&in->wait);
    wake_up(&poll_wait);
}

static struct event *pop(struct instance *in)
{
    struct event *e = in->head;

    in->head = e->next;
    if (in->head == NULL)
        in->tail = NULL;
    in->nevents--;

    return e;
}

/* Ends a watch */
static void drop(struct inotify_watch *w)
{
    struct inotify_watch **link;
    struct vnode *vp = w->vnode;

    for (link = &w->in->watches; *link != w; link = &(*link)->next)
        ;
    *link = w->next;
    for (link = &vp->watches; *link != w; link = &(*link)->vnode_next)
        ;
    *link = w->vnode_next;
    if (w->all_prev != NULL)
        w->all_prev->all_next = w->all_next;
    else
        all = w->all_next;
    if (w->all_next != NULL)
        w->all_next->all_prev = w->all_prev;
    nwatches--;
    kfree(w);
    vnode_put(vp);
}

/* Returns whether the watch has ended */
static int tell(struct inotify_watch *w, uint32_t event, int isdir, uint32_t cookie, const char *name)
{
    if (!(w->mask & event))
        return 0;
    queue(w->in, w->wd, event | (isdir ? IN_ISDIR : 0), cookie, name);
    if (!(w->mask & IN_ONESHOT))
        return 0;
    queue(w->in, w->wd, IN_IGNORED, 0, NULL);
    drop(w);

    return 1;
}

void inotify_entry(struct vnode *dir, uint32_t event, const char *name, int isdir, uint32_t cookie)
{
    struct inotify_watch *w, *next;

    if (nwatches == 0)
        return;
    if (event & (IN_CREATE | IN_MOVED_TO))
        generation++;
    for (w = dir->watches; w != NULL; w = next) {
        next = w->vnode_next;
        tell(w, event, isdir, cookie, name);
    }
}

uint32_t inotify_cookie(void)
{
    static uint32_t last;

    return ++last;
}

/* Returns 0 if surely nobody watches this file, or its directory */
static int tell_all(struct vnode *vp, uint32_t event, const char *path)
{
    int isdir = S_ISDIR(vp->mode), found = 0;
    const char *name = path != NULL ? strrchr(path, '/') : NULL;
    struct inotify_watch *w, *next;

    for (w = vp->watches; w != NULL; w = next) {
        next = w->vnode_next;
        tell(w, event, isdir, 0, NULL);
        found = 1;
    }
    name = name != NULL ? name + 1 : path;
    if (name == NULL || name[0] == '\0' || !strcmp(name, ".") || !strcmp(name, ".."))
        return found;
    for (w = all; w != NULL; w = next) {
        struct vnode *dir = w->vnode, *entry;

        next = w->all_next;
        if (dir->mnt != vp->mnt || !S_ISDIR(dir->mode) || dir->unlinked || dir->ops->lookup == NULL)
            continue;
        if (!(w->mask & event)) {
            found = 1;      /* perhaps: not worth a lookup */
            continue;
        }
        if (dir->ops->lookup(dir, name, &entry))
            continue;
        if (entry == vp) {
            found = 1;
            tell(w, event, isdir, 0, name);
        }
        vnode_put(entry);
    }

    return found;
}

void inotify_vnode(struct vnode *vp, uint32_t event, const char *path)
{
    if (nwatches > 0)
        tell_all(vp, event, path);
}

void inotify_file(struct file *f, uint32_t event)
{
    if (nwatches == 0 || f->unwatched == generation)
        return;
    if (!tell_all(f->vnode, event, f->path))
        f->unwatched = generation;
}

void inotify_unlinked(struct vnode *vp)
{
    struct inotify_watch *w;

    if (!vp->unlinked) {
        inotify_vnode(vp, IN_ATTRIB, NULL);
        return;
    }
    while ((w = vp->watches) != NULL) {
        if (w->mask & IN_DELETE_SELF)
            queue(w->in, w->wd, IN_DELETE_SELF | (S_ISDIR(vp->mode) ? IN_ISDIR : 0), 0, NULL);
        queue(w->in, w->wd, IN_IGNORED, 0, NULL);
        drop(w);
    }
}

int inotify_refs(struct vnode *vp)
{
    int n = 0;

    for (struct inotify_watch *w = vp->watches; w != NULL; w = w->vnode_next)
        n++;

    return n;
}

void inotify_unmount(struct mount *m)
{
    struct inotify_watch *next;

    for (struct inotify_watch *w = all; w != NULL; w = next) {
        next = w->all_next;
        if (w->vnode->mnt != m)
            continue;
        queue(w->in, w->wd, IN_UNMOUNT, 0, NULL);
        queue(w->in, w->wd, IN_IGNORED, 0, NULL);
        drop(w);
    }
}

/* ---- what programs see ---- */

int inotify_create(int flags)
{
    struct instance *in;
    struct file *f;
    int fd;

    if (flags & ~(IN_NONBLOCK | IN_CLOEXEC))
        return -EINVAL;
    in = kcalloc(1, sizeof(*in));
    if (in == NULL)
        return -ENOMEM;
    f = file_alloc(&inotify_ops, O_RDONLY | (flags & O_NONBLOCK), 0600, in, NULL);
    if (f == NULL) {
        kfree(in);
        return -ENOMEM;
    }
    fd = fd_install(current, f, 0, (flags & IN_CLOEXEC) != 0);
    if (fd < 0)
        file_put(f);

    return fd;
}

int inotify_watch_vnode(struct file *f, struct vnode *vp, uint32_t mask)
{
    struct instance *in = f->priv;
    struct inotify_watch *w;

    if (f->ops != &inotify_ops || !(mask & IN_ALL_EVENTS))
        return -EINVAL;
    if ((mask & IN_ONLYDIR) && !S_ISDIR(vp->mode))
        return -ENOTDIR;
    generation++;
    for (w = in->watches; w != NULL; w = w->next)
        if (w->vnode == vp) {
            if (mask & IN_MASK_CREATE)
                return -EEXIST;
            w->mask = ((mask & IN_MASK_ADD) ? w->mask : 0) | (mask & WATCH_BITS);
            return w->wd;
        }
    if (nwatches >= WATCHES_MAX || in->last_wd == 0x7FFFFFFF)
        return -ENOSPC;
    w = kcalloc(1, sizeof(*w));
    if (w == NULL)
        return -ENOMEM;
    w->in = in;
    w->wd = ++in->last_wd;
    w->mask = mask & WATCH_BITS;
    w->next = in->watches;
    in->watches = w;
    w->vnode = vnode_get(vp);
    w->vnode_next = vp->watches;
    vp->watches = w;
    w->all_next = all;
    if (all != NULL)
        all->all_prev = w;
    all = w;
    nwatches++;

    return w->wd;
}

int inotify_unwatch(struct file *f, int wd)
{
    struct instance *in = f->priv;

    if (f->ops != &inotify_ops)
        return -EINVAL;
    for (struct inotify_watch *w = in->watches; w != NULL; w = w->next)
        if (w->wd == wd) {
            queue(in, wd, IN_IGNORED, 0, NULL);
            drop(w);
            return 0;
        }

    return -EINVAL;
}

static size_t event_size(const struct event *e)
{
    return sizeof(e->ev) + e->ev.len;
}

static ssize_t inotify_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct instance *in = f->priv;
    size_t done = 0;

    (void) pos;
    while (in->head == NULL) {
        if (f->flags & O_NONBLOCK)
            return -EAGAIN;
        if (sleep_on(&in->wait, 0) == -EINTR)
            return -ERESTARTSYS;
    }
    while (in->head != NULL && event_size(in->head) <= n - done) {
        struct event *e = pop(in);

        memcpy((uint8_t *) buf + done, &e->ev, event_size(e));
        done += event_size(e);
        kfree(e);
    }

    return done > 0 ? (ssize_t) done : -EINVAL;
}

static int inotify_poll(struct file *f, int events)
{
    struct instance *in = f->priv;

    return in->head != NULL ? events & POLLIN : 0;
}

static int inotify_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct instance *in = f->priv;
    int n = 0;

    if (request != FIONREAD)
        return -ENOTTY;
    for (struct event *e = in->head; e != NULL; e = e->next)
        n += (int) event_size(e);

    return copy_to_user((void *) arg, &n, sizeof(n));
}

static int inotify_stat(struct file *f, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_ino = (__b_ino_t) (uintptr_t) f->priv;
    st->st_mode = f->mode;
    st->st_nlink = 1;
    st->st_blksize = 4096;

    return 0;
}

static void inotify_close(struct file *f)
{
    struct instance *in = f->priv;

    while (in->watches != NULL)
        drop(in->watches);
    while (in->head != NULL)
        kfree(pop(in));
    kfree(in);
}

static const struct file_ops inotify_ops = {
    .read = inotify_read,
    .poll = inotify_poll,
    .ioctl = inotify_ioctl,
    .stat = inotify_stat,
    .close = inotify_close,
};
