#include <fs/pipe.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>
#include <butos/ioctl.h>
#include <arch/uaccess.h>

/* Ring buffer shared by both ends: readers block while it's empty, writers while it's full */
struct pipe {
    uint8_t *buf;
    size_t head;        /* next byte to read */
    size_t count;       /* bytes stored */
    int readers;
    int writers;
    struct wait_queue read_wait;
    struct wait_queue write_wait;
};

static void pipe_wake(struct wait_queue *wq)
{
    wake_up(wq);
    wake_up(&poll_wait);
}

static ssize_t pipe_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct pipe *p = f->priv;
    uint8_t *out = buf;
    size_t done = 0;

    (void) pos;
    if (n == 0)
        return 0;
    while (p->count == 0) {
        if (p->writers == 0)
            return 0;
        if (f->flags & O_NONBLOCK)
            return -EAGAIN;
        if (sleep_on(&p->read_wait, 0) == -EINTR)
            return -ERESTARTSYS;
    }
    while (done < n && p->count > 0) {
        size_t chunk = MIN(n - done, MIN(p->count, PIPE_SIZE - p->head));

        memcpy(out + done, p->buf + p->head, chunk);
        p->head = (p->head + chunk) % PIPE_SIZE;
        p->count -= chunk;
        done += chunk;
    }
    if (p->count == 0)
        p->head = 0;
    pipe_wake(&p->write_wait);

    return (ssize_t) done;
}

static ssize_t pipe_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct pipe *p = f->priv;
    const uint8_t *in = buf;
    size_t done = 0;

    (void) pos;
    while (done < n) {
        size_t space, chunk, tail;

        if (p->readers == 0) {
            signal_send(current, SIGPIPE);
            return done ? (ssize_t) done : -EPIPE;
        }
        space = PIPE_SIZE - p->count;
        /* Small writes go in at once or not at all */
        if (space == 0 || (n <= PIPE_BUF && space < n - done)) {
            if (f->flags & O_NONBLOCK)
                return done ? (ssize_t) done : -EAGAIN;
            if (sleep_on(&p->write_wait, 0) == -EINTR)
                return done ? (ssize_t) done : -ERESTARTSYS;
            continue;
        }
        while (space > 0 && done < n) {
            tail = (p->head + p->count) % PIPE_SIZE;
            chunk = MIN(n - done, MIN(space, PIPE_SIZE - tail));
            memcpy(p->buf + tail, in + done, chunk);
            p->count += chunk;
            space -= chunk;
            done += chunk;
        }
        pipe_wake(&p->read_wait);
    }

    return (ssize_t) done;
}

static int pipe_poll(struct file *f, int events)
{
    struct pipe *p = f->priv;
    int revents = 0;

    if ((f->flags & O_ACCMODE) == O_RDONLY) {
        if (p->count > 0)
            revents |= POLLIN;
        if (p->writers == 0)
            revents |= POLLHUP;
    } else {
        if (p->readers == 0)
            revents |= POLLERR;
        else if (p->count < PIPE_SIZE)
            revents |= POLLOUT;
    }

    return revents & (events | POLLHUP | POLLERR);
}

static int pipe_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct pipe *p = f->priv;
    int n = (int) p->count;

    if (request != FIONREAD)
        return -ENOTTY;

    return copy_to_user((void *) arg, &n, sizeof(n));
}

static int pipe_stat(struct file *f, struct stat *st)
{
    struct pipe *p = f->priv;

    memset(st, 0, sizeof(*st));
    st->st_dev = 4;
    st->st_ino = (__b_ino_t) (uintptr_t) p;
    st->st_mode = S_IFIFO | 0600;
    st->st_nlink = 1;
    st->st_blksize = PIPE_BUF;
    st->st_size = (off_t) p->count;

    return 0;
}

static void pipe_close(struct file *f)
{
    struct pipe *p = f->priv;

    if ((f->flags & O_ACCMODE) == O_RDONLY) {
        p->readers--;
        pipe_wake(&p->write_wait);
    } else {
        p->writers--;
        pipe_wake(&p->read_wait);
    }
    if (p->readers == 0 && p->writers == 0) {
        pmm_free_contig(virt_to_phys(p->buf), PIPE_SIZE / PAGE_SIZE);
        kfree(p);
    }
}

static const struct file_ops pipe_ops = {
    .read = pipe_read,
    .write = pipe_write,
    .ioctl = pipe_ioctl,
    .poll = pipe_poll,
    .stat = pipe_stat,
    .close = pipe_close,
};

int pipe_create(struct file *out[2], int flags)
{
    struct pipe *p = kcalloc(1, sizeof(*p));
    uintptr_t buf;

    if (p == NULL)
        return -ENOMEM;
    buf = pmm_alloc_contig(PIPE_SIZE / PAGE_SIZE);
    if (buf == 0) {
        kfree(p);
        return -ENOMEM;
    }
    p->buf = phys_to_virt(buf);
    out[0] = file_alloc(&pipe_ops, O_RDONLY | (flags & O_NONBLOCK), S_IFIFO | 0600, p, NULL);
    out[1] = file_alloc(&pipe_ops, O_WRONLY | (flags & O_NONBLOCK), S_IFIFO | 0600, p, NULL);
    if (out[0] == NULL || out[1] == NULL) {
        kfree(out[0]);
        kfree(out[1]);
        pmm_free_contig(buf, PIPE_SIZE / PAGE_SIZE);
        kfree(p);
        return -ENOMEM;
    }
    p->readers = 1;
    p->writers = 1;

    return 0;
}
