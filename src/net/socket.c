#include <net/socket.h>
#include <net/net.h>
#include <net/fdlist.h>
#include <net/inet.h>
#include <proc/cred.h>
#include <proc/signal.h>
#include <arch/cpu.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>
#include <butos/time.h>

static const struct {
    int domain, type;
    int protocol;               /* default one */
    int any;                    /* other protocols are accepted too */
    const struct sock_ops *ops;
} protocols[] = {
    { AF_UNIX, SOCK_STREAM, 0, 0, &unix_stream_ops },
    { AF_UNIX, SOCK_DGRAM, 0, 0, &unix_dgram_ops },
    { AF_INET, SOCK_STREAM, IPPROTO_TCP, 0, &tcp_ops },
    { AF_INET, SOCK_DGRAM, IPPROTO_UDP, 0, &udp_ops },
    { AF_INET, SOCK_RAW, 0, 1, &raw_ops },
};

struct socket *sock_alloc(int domain, int type, int protocol, const struct sock_ops *ops)
{
    struct socket *so = kcalloc(1, sizeof(*so));

    if (so == NULL)
        return NULL;
    so->domain = domain;
    so->type = type;
    so->protocol = protocol;
    so->ops = ops;
    so->rcvbuf = SOCK_RCVBUF;

    return so;
}

int sock_create(int domain, int type, int protocol, struct socket **out)
{
    int err = -EAFNOSUPPORT;

    for (size_t i = 0; i < ARR_SIZE(protocols); i++) {
        struct socket *so;

        if (protocols[i].domain != domain)
            continue;
        if (protocols[i].type != type) {
            if (err == -EAFNOSUPPORT)
                err = -ESOCKTNOSUPPORT;
            continue;
        }
        if (protocol == 0)
            protocol = protocols[i].protocol;
        if (protocol != protocols[i].protocol && !protocols[i].any)
            return -EPROTONOSUPPORT;
        if (protocol == 0 && protocols[i].any)
            return -EPROTONOSUPPORT;    /* there is no default to fall back on */
        if (type == SOCK_RAW && !is_root())
            return -EPERM;
        so = sock_alloc(domain, type, protocol, protocols[i].ops);
        if (so == NULL)
            return -ENOMEM;
        err = so->ops->create(so);
        if (err) {
            kfree(so);
            return err;
        }
        *out = so;
        return 0;
    }

    return err;
}

void sock_free(struct socket *so)
{
    if (so == NULL)
        return;
    so->ops->close(so);
    sock_wake(so);
    kfree(so);
}

void sock_wake(struct socket *so)
{
    wake_up(&so->wait);
    wake_up(&poll_wait);
}

int sock_wait(struct socket *so, int flags, uint32_t start, uint32_t timeo)
{
    uint32_t left = 0;

    if (flags & MSG_DONTWAIT)
        return -EAGAIN;
    /* What this process just sent may be for this host, and be the event it waits for */
    if (net_poll())
        return 0;
    if (timeo) {
        if (ticks - start >= timeo)
            return -EAGAIN;
        left = timeo - (ticks - start);
    }
    if (sleep_on(&so->wait, left) == -EINTR)
        return timeo ? -EINTR : -ERESTARTSYS;

    return 0;
}

int sock_error(struct socket *so)
{
    uint32_t flags = irq_save();
    int err = so->err;

    so->err = 0;
    irq_restore(flags);

    return -err;
}

ssize_t sock_send(struct socket *so, const void *buf, size_t n, int flags,
                  const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    ssize_t r;

    if (flags & MSG_OOB)
        return -EOPNOTSUPP;
    r = so->ops->send(so, buf, n, flags, addr, len, fds);
    if (r == -EPIPE && !(flags & MSG_NOSIGNAL))
        signal_send(current, SIGPIPE);

    return r;
}

ssize_t sock_recv(struct socket *so, void *buf, size_t n, int flags,
                  struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    struct sockaddr_storage ss;
    struct fdlist *list = NULL;
    size_t sslen;
    ssize_t r;
    int mf;

    if (flags & MSG_OOB)
        return -EINVAL;
    if (from == NULL)
        from = &ss;
    if (fromlen == NULL)
        fromlen = &sslen;
    if (msg_flags == NULL)
        msg_flags = &mf;
    *fromlen = 0;
    *msg_flags = 0;

    r = so->ops->recv(so, buf, n, flags, from, fromlen, msg_flags, &list);
    if (fds != NULL)
        *fds = list;
    else
        fdlist_free(list);

    return r;
}

/* ---- options ---- */

static int set_flag(struct socket *so, unsigned opt, const void *val, size_t len)
{
    int on;

    if (len < sizeof(on))
        return -EINVAL;
    memcpy(&on, val, sizeof(on));
    so->options = on ? so->options | opt : so->options & ~opt;

    return 0;
}

static int set_timeout(uint32_t *timeo, const void *val, size_t len)
{
    struct timeval tv;

    if (len < sizeof(tv))
        return -EINVAL;
    memcpy(&tv, val, sizeof(tv));
    if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= 1000000)
        return -EDOM;
    if (tv.tv_sec > 0x7FFFFFFF / BUTOS_HZ - 1)
        tv.tv_sec = 0x7FFFFFFF / BUTOS_HZ - 1;
    *timeo = (uint32_t) tv.tv_sec * BUTOS_HZ +
             ((uint32_t) tv.tv_usec * BUTOS_HZ + 999999) / 1000000;

    return 0;
}

int sock_setsockopt(struct socket *so, int level, int name, const void *val, size_t len)
{
    struct linger lg;
    int n;

    if (level != SOL_SOCKET)
        return so->ops->setsockopt != NULL ? so->ops->setsockopt(so, level, name, val, len) : -ENOPROTOOPT;
    switch (name) {
    case SO_REUSEADDR:
        return set_flag(so, SOPT_REUSEADDR, val, len);
    case SO_BROADCAST:
        return set_flag(so, SOPT_BROADCAST, val, len);
    case SO_KEEPALIVE:
        n = set_flag(so, SOPT_KEEPALIVE, val, len);
        /* TCP has a timer to start */
        if (n == 0 && so->ops->setsockopt != NULL)
            so->ops->setsockopt(so, level, name, val, len);
        return n;
    case SO_LINGER:
        if (len < sizeof(lg))
            return -EINVAL;
        memcpy(&lg, val, sizeof(lg));
        so->options &= ~SOPT_LINGER0;
        if (lg.l_onoff && lg.l_linger == 0)
            so->options |= SOPT_LINGER0;
        return 0;
    case SO_RCVTIMEO:
        return set_timeout(&so->rcvtimeo, val, len);
    case SO_SNDTIMEO:
        return set_timeout(&so->sndtimeo, val, len);
    case SO_RCVBUF:
        if (len < sizeof(n))
            return -EINVAL;
        memcpy(&n, val, sizeof(n));
        so->rcvbuf = (size_t) MIN(MAX(n, 2048), 1024 * 1024);
        return 0;
    case SO_SNDBUF:
    case SO_DONTROUTE:
    case SO_OOBINLINE:
    case SO_DEBUG:
    case SO_RCVLOWAT:
    case SO_SNDLOWAT:
        /* Accepted without effect */
        return len < sizeof(int) ? -EINVAL : 0;
    default:
        return so->ops->setsockopt != NULL ? so->ops->setsockopt(so, level, name, val, len) : -ENOPROTOOPT;
    }
}

static void put_opt(void *val, size_t *len, const void *data, size_t n)
{
    *len = MIN(*len, n);
    memcpy(val, data, *len);
}

int sock_getsockopt(struct socket *so, int level, int name, void *val, size_t *len)
{
    struct timeval tv;
    struct linger lg;
    uint32_t t;
    int n = 0;

    if (level != SOL_SOCKET)
        return so->ops->getsockopt != NULL ? so->ops->getsockopt(so, level, name, val, len) : -ENOPROTOOPT;
    switch (name) {
    case SO_TYPE:
        n = so->type;
        break;
    case SO_DOMAIN:
        n = so->domain;
        break;
    case SO_PROTOCOL:
        n = so->protocol;
        break;
    case SO_ERROR:
        n = -sock_error(so);
        break;
    case SO_REUSEADDR:
        n = (so->options & SOPT_REUSEADDR) != 0;
        break;
    case SO_BROADCAST:
        n = (so->options & SOPT_BROADCAST) != 0;
        break;
    case SO_KEEPALIVE:
        n = (so->options & SOPT_KEEPALIVE) != 0;
        break;
    case SO_RCVBUF:
        n = so->type == SOCK_STREAM ? SOCK_CHUNK : (int) so->rcvbuf;
        break;
    case SO_SNDBUF:
        n = SOCK_CHUNK;
        break;
    case SO_RCVLOWAT:
    case SO_SNDLOWAT:
        n = 1;
        break;
    case SO_DONTROUTE:
    case SO_OOBINLINE:
    case SO_DEBUG:
        break;
    case SO_LINGER:
        lg.l_onoff = (so->options & SOPT_LINGER0) != 0;
        lg.l_linger = 0;
        put_opt(val, len, &lg, sizeof(lg));
        return 0;
    case SO_RCVTIMEO:
    case SO_SNDTIMEO:
        t = name == SO_RCVTIMEO ? so->rcvtimeo : so->sndtimeo;
        tv.tv_sec = (long) (t / BUTOS_HZ);
        tv.tv_usec = (long) (t % BUTOS_HZ * (1000000 / BUTOS_HZ));
        put_opt(val, len, &tv, sizeof(tv));
        return 0;
    default:
        return so->ops->getsockopt != NULL ? so->ops->getsockopt(so, level, name, val, len) : -ENOPROTOOPT;
    }
    put_opt(val, len, &n, sizeof(n));

    return 0;
}

/* ---- open file ---- */

static int msg_flags_of(struct file *f)
{
    return (f->flags & O_NONBLOCK) ? MSG_DONTWAIT : 0;
}

static ssize_t sockf_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    (void) pos;
    return sock_recv(f->priv, buf, n, msg_flags_of(f), NULL, NULL, NULL, NULL);
}

static ssize_t sockf_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    (void) pos;
    return sock_send(f->priv, buf, n, msg_flags_of(f), NULL, 0, NULL);
}

static int sockf_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct socket *so = f->priv;

    return so->ops->ioctl != NULL ? so->ops->ioctl(so, request, arg) : -ENOTTY;
}

static int sockf_poll(struct file *f, int events)
{
    struct socket *so = f->priv;
    int revents = so->ops->poll(so);

    if (so->err)
        revents |= POLLERR | POLLIN | POLLOUT;

    return revents & (events | POLLHUP | POLLERR);
}

static int sockf_stat(struct file *f, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = 5;
    st->st_ino = (__b_ino_t) (uintptr_t) f->priv;
    st->st_mode = f->mode;
    st->st_nlink = 1;
    st->st_blksize = 4096;

    return 0;
}

static void sockf_close(struct file *f)
{
    sock_free(f->priv);
}

static const struct file_ops sock_file_ops = {
    .read = sockf_read,
    .write = sockf_write,
    .ioctl = sockf_ioctl,
    .poll = sockf_poll,
    .stat = sockf_stat,
    .close = sockf_close,
};

struct file *sock_file(struct socket *so, int flags)
{
    so->file = file_alloc(&sock_file_ops, O_RDWR | (flags & SOCK_NONBLOCK), S_IFSOCK | 0777, so, NULL);

    return so->file;
}

struct socket *sock_of(struct file *f)
{
    return f != NULL && f->ops == &sock_file_ops ? f->priv : NULL;
}
