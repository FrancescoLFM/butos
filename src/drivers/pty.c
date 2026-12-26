#include <drivers/pty.h>
#include <drivers/tty.h>
#include <fs/vfs.h>
#include <net/ring.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <libs/print.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

/* Group of the terminals (tty in /etc/group) */
#define TTY_GID     5

struct pty {
    struct tty tty;             /* the slave */
    char name[8];
    int n;
    int master;                 /* the master is open */
    int locked;
    int used;                   /* the slave has been opened */
    struct ring out;            /* written by the slave, not read by the master yet */
    struct wait_queue wait;     /* readers of the master */
    struct vattr attr;          /* of /dev/pts/<n> */
};

static struct pty *ptys[PTY_MAX];

static struct pty *pty_of(struct tty *t)
{
    return (struct pty *) t;    /* first member */
}

static void wake_master(struct pty *p)
{
    wake_up(&p->wait);
    wake_up(&poll_wait);
}

/* ---- slave side: what the terminal driver calls ---- */

/* The echo of the input doesn't wait: what doesn't fit is lost */
static void slave_output(struct tty *t, const char *buf, size_t n)
{
    struct pty *p = pty_of(t);

    if (ring_put(&p->out, buf, n) > 0)
        wake_master(p);
}

static size_t slave_room(struct tty *t)
{
    return ring_space(&pty_of(t)->out);
}

static void pty_free(struct pty *p)
{
    ptys[p->n] = NULL;
    ring_free(&p->out);
    kfree(p);
}

static void slave_closed(struct tty *t)
{
    struct pty *p = pty_of(t);

    if (p->master)
        wake_master(p);
    else
        pty_free(p);
}

int pty_exists(int n)
{
    return n >= 0 && n < PTY_MAX && ptys[n] != NULL && ptys[n]->master;
}

struct vattr *pty_attr(int n)
{
    return &ptys[n]->attr;
}

int pty_open_slave(int n, struct file *f)
{
    if (!pty_exists(n))
        return -ENXIO;
    if (ptys[n]->locked)
        return -EIO;
    ptys[n]->used = 1;

    return tty_open(&ptys[n]->tty, f);
}

/* ---- master side ---- */

static int slave_gone(struct pty *p)
{
    return p->used && p->tty.opens == 0;
}

static ssize_t master_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct pty *p = f->priv;
    uint32_t flags;

    (void) pos;
    if (n == 0)
        return 0;
    flags = irq_save();
    while (p->out.len == 0) {
        int err = 0;

        if (slave_gone(p))
            err = -EIO;
        else if (f->flags & O_NONBLOCK)
            err = -EAGAIN;
        else if (sleep_on(&p->wait, 0) == -EINTR)
            err = -ERESTARTSYS;
        if (err) {
            irq_restore(flags);
            return err;
        }
    }
    n = ring_peek(&p->out, 0, buf, n);
    ring_drop(&p->out, n);
    irq_restore(flags);
    tty_wake_room(&p->tty);

    return (ssize_t) n;
}

static ssize_t master_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct pty *p = f->priv;
    const char *in = buf;
    size_t done = 0;

    (void) pos;
    while (done < n) {
        uint32_t flags = irq_save();
        size_t room = MIN(tty_input_room(&p->tty), (size_t) 256);
        int err = 0;

        if (room == 0) {
            /* Until the slave reads */
            if (f->flags & O_NONBLOCK)
                err = -EAGAIN;
            else if (sleep_on(&p->tty.room_wait, 0) == -EINTR)
                err = -ERESTARTSYS;
        }
        for (; room > 0 && done < n; room--)
            tty_input(&p->tty, in[done++]);
        irq_restore(flags);
        if (err)
            return done ? (ssize_t) done : err;
    }

    return (ssize_t) n;
}

static int master_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct pty *p = f->priv;
    int v;

    switch (request) {
    case TIOCGPTN:
        v = p->n;
        break;
    case TIOCGPTLCK:
        v = p->locked;
        break;
    case FIONREAD:
        v = (int) p->out.len;
        break;
    case TIOCSPTLCK:
        if (copy_from_user(&v, (void *) arg, sizeof(v)))
            return -EFAULT;
        p->locked = v != 0;
        return 0;
    default:
        return tty_control(&p->tty, request, arg, 1);
    }

    return copy_to_user((void *) arg, &v, sizeof(v)) ? -EFAULT : 0;
}

static int master_poll(struct file *f, int events)
{
    struct pty *p = f->priv;
    int revents = 0;

    if (p->out.len > 0)
        revents |= POLLIN;
    if (tty_input_room(&p->tty) > 0)
        revents |= POLLOUT;
    if (slave_gone(p))
        revents |= POLLHUP;

    return revents & (events | POLLHUP);
}

static void master_close(struct file *f)
{
    struct pty *p = f->priv;

    p->master = 0;
    tty_hangup(&p->tty);
    if (p->tty.opens == 0)
        pty_free(p);
}

static const struct file_ops master_ops = {
    .read = master_read,
    .write = master_write,
    .ioctl = master_ioctl,
    .poll = master_poll,
    .stat = vnode_file_stat,
    .close = master_close,
};

int pty_open_master(struct file *f)
{
    struct pty *p;
    int n = 0, err;

    while (n < PTY_MAX && ptys[n] != NULL)
        n++;
    if (n == PTY_MAX)
        return -ENOSPC;
    p = kcalloc(1, sizeof(*p));
    if (p == NULL)
        return -ENOMEM;
    err = ring_alloc(&p->out);
    if (err) {
        kfree(p);
        return err;
    }
    ksnprintf(p->name, sizeof(p->name), "pts/%d", n);
    tty_init(&p->tty, p->name, slave_output, 24, 80);
    p->tty.rdev = (PTY_MAJOR << 8) | (uint32_t) n;
    p->tty.room = slave_room;
    p->tty.closed = slave_closed;
    p->n = n;
    p->master = 1;
    p->locked = 1;
    p->attr.mode = 0620;
    p->attr.uid = current->cred.euid;
    p->attr.gid = TTY_GID;
    ptys[n] = p;
    f->ops = &master_ops;
    f->priv = p;

    return 0;
}
