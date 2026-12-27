/*
 * AF_UNIX sockets: streams and datagrams between processes of this system.
 *
 * Every socket keeps what it has received (a byte ring for streams, a list
 * of messages for datagrams) and writers put data straight into their
 * peer. Names are sockets created in a filesystem (tmpfs only, FAT32 has
 * no such files) or strings of the abstract namespace (sun_path[0] == 0),
 * which vanish with the socket.
 *
 * Messages may carry open files (SCM_RIGHTS), which stay referenced while
 * they are queued: on a datagram, or on a stream at the position of the bytes
 * they came with. A socket can end up queued only on sockets that nobody can
 * reach anymore, itself included: unix_gc finds those.
 *
 * Nothing here runs from interrupts and the kernel is not preemptible, so
 * no locking is needed: only sock_wait gives up the CPU, and afterwards
 * the peer must be looked at again because it may be gone.
 */

#include <net/socket.h>
#include <net/net.h>
#include <net/ring.h>
#include <net/fdlist.h>
#include <fs/vfs.h>
#include <proc/proc.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

/* Offset of sun_path in struct sockaddr_un */
#define PATH_OFFSET     sizeof(__b_sa_family_t)
/* Files that can be queued in the whole system */
#define TRANSIT_MAX     1024

enum ustate { U_IDLE, U_LISTEN, U_CONNECTED, U_CLOSED };

struct umsg {
    struct umsg *next;
    struct fdlist *fds;
    struct sockaddr_un from;
    size_t fromlen;
    size_t len;
    uint8_t data[];
};

struct usock {
    struct usock *next;         /* every socket */
    struct socket *so;
    enum ustate state;
    struct usock *peer;         /* NULL once it's gone */
    int shut;                   /* 1 << SHUT_RD, 1 << SHUT_WR */

    struct sockaddr_un name;
    size_t namelen;             /* 0: no name */
    int bound;                  /* the one reached by the name (accepted sockets share it) */
    struct vnode *vnode;        /* file it is bound to */
    struct ucred self, other;   /* listening: who called listen; connected: SO_PEERCRED */

    struct ring rx;             /* streams */
    uint32_t rx_pos;            /* position in the stream of the first byte of rx */
    struct fdlist *fds;         /* files that came with the bytes of rx, in order */
    struct umsg *msgs, **msgs_tail;
    size_t msg_bytes;           /* datagrams */

    struct usock *pending;      /* listening: connections to accept, oldest first */
    struct usock *pending_next;
    int npending, backlog;

    int transit;                /* times its own file is queued somewhere */
    int mark;                   /* unix_gc */
};

static struct usock *usocks;
static int files_in_transit, sockets_in_transit;

static struct usock *usock_new(struct socket *so)
{
    struct usock *u = kcalloc(1, sizeof(*u));

    if (u == NULL)
        return NULL;
    u->so = so;
    u->msgs_tail = &u->msgs;
    u->other = (struct ucred) { 0, (uid_t) -1, (gid_t) -1 };
    u->next = usocks;
    usocks = u;
    so->pcb = u;

    return u;
}

static int unix_create(struct socket *so)
{
    return usock_new(so) != NULL ? 0 : -ENOMEM;
}

/* ---- open files in transit ---- */

/* Lists to free, chained; freeing one may close sockets with more of them */
static struct fdlist *doomed;
static int gc_wanted, reaping;

static struct usock *usock_of(struct file *f)
{
    struct socket *so = sock_of(f);

    return so != NULL && so->domain == AF_UNIX ? so->pcb : NULL;
}

/* The files of l enter (1) or leave (-1) a queue */
static void count_transit(struct fdlist *l, int by)
{
    if (l == NULL)
        return;
    files_in_transit += by * l->n;
    for (int i = 0; i < l->n; i++) {
        struct usock *u = usock_of(l->files[i]);

        if (u != NULL) {
            u->transit += by;
            sockets_in_transit += by;
        }
    }
}

static void doom(struct fdlist *l)
{
    l->next = doomed;
    doomed = l;
}

/* The files queued on u are not going to be received */
static void doom_queue(struct usock *u)
{
    while (u->fds != NULL) {
        struct fdlist *l = u->fds;

        u->fds = l->next;
        count_transit(l, -1);
        doom(l);
    }
    for (struct umsg *m = u->msgs; m != NULL; m = m->next) {
        if (m->fds != NULL) {
            count_transit(m->fds, -1);
            doom(m->fds);
            m->fds = NULL;
        }
    }
}

static int mark_list(struct fdlist *l)
{
    int found = 0;

    for (int i = 0; l != NULL && i < l->n; i++) {
        struct usock *u = usock_of(l->files[i]);

        if (u != NULL && !u->mark)
            found = u->mark = 1;
    }

    return found;
}

/*
 * Empties the queues of the sockets that can't be reached. Reachable are
 * those with a reference besides the ones of the queues, and those queued on
 * a reachable one, or on a connection waiting to be accepted by it.
 */
static void unix_gc(void)
{
    int again;

    for (struct usock *u = usocks; u != NULL; u = u->next)
        u->mark = u->so->file != NULL && u->so->file->refcount > u->transit;
    do {
        again = 0;
        for (struct usock *u = usocks; u != NULL; u = u->next) {
            if (u->mark != 1)
                continue;
            u->mark = 2;        /* queues seen */
            for (struct fdlist *l = u->fds; l != NULL; l = l->next)
                again |= mark_list(l);
            for (struct umsg *m = u->msgs; m != NULL; m = m->next)
                again |= mark_list(m->fds);
            for (struct usock *p = u->pending; p != NULL; p = p->pending_next)
                if (!p->mark)
                    again = p->mark = 1;
        }
    } while (again);
    for (struct usock *u = usocks; u != NULL; u = u->next)
        if (!u->mark)
            doom_queue(u);
}

/* Drops what is doomed. Closing a file here may doom more: it waits for its turn
   instead of nesting, however long the chain of sockets is */
static void reap(void)
{
    if (reaping)
        return;
    reaping = 1;
    while (doomed != NULL || gc_wanted) {
        struct fdlist *l = doomed;

        if (l == NULL) {
            gc_wanted = 0;
            if (sockets_in_transit > 0)
                unix_gc();
            continue;
        }
        doomed = l->next;
        for (int i = 0; i < l->n; i++)
            file_put(l->files[i]);
        kfree(l);
    }
    reaping = 0;
}

void fdlist_free(struct fdlist *l)
{
    if (l == NULL)
        return;
    doom(l);
    reap();
}

/* For MSG_PEEK: the files are received, and stay in the queue */
static struct fdlist *fdlist_copy(const struct fdlist *l)
{
    struct fdlist *c = kalloc(sizeof(*c));

    if (c != NULL) {
        *c = *l;
        for (int i = 0; i < c->n; i++)
            file_get(c->files[i]);
    }

    return c;
}

/* Whether the files of l (may be NULL) can be queued now */
static int check_transit(struct fdlist *l)
{
    if (l == NULL)
        return 0;
    if (files_in_transit + l->n > TRANSIT_MAX) {
        /* Perhaps nobody can reach them anymore */
        gc_wanted = 1;
        reap();
    }

    return files_in_transit + l->n > TRANSIT_MAX ? -ETOOMANYREFS : 0;
}

/* ---- names ---- */

/* Checks a caller's address and copies it NUL-terminated, returns its canonical length */
static int parse_name(const struct sockaddr *addr, size_t len, struct sockaddr_un *out)
{
    if (len < sizeof(__b_sa_family_t))
        return -EINVAL;
    if (addr->sa_family != AF_UNIX)
        return -EAFNOSUPPORT;
    if (len <= PATH_OFFSET || len > sizeof(*out))
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    memcpy(out, addr, len);
    if (out->sun_path[0] == '\0')
        return (int) len;       /* abstract: every byte counts */
    len = strnlen(out->sun_path, sizeof(out->sun_path));
    if (len == sizeof(out->sun_path))
        return -ENAMETOOLONG;

    return (int) (PATH_OFFSET + len + 1);
}

static int same_name(struct usock *u, const struct sockaddr_un *name, size_t len)
{
    return u->namelen == len && !memcmp(&u->name, name, len);
}

/* Socket of the given type bound to a name */
static int find_name(const struct sockaddr *addr, size_t len, int type, struct usock **out)
{
    struct vnode *vp = NULL;
    struct sockaddr_un name;
    struct usock *u;
    int n = parse_name(addr, len, &name);

    if (n < 0)
        return n;
    if (name.sun_path[0] != '\0') {
        int err = vfs_lookup_socket(name.sun_path, &vp);

        if (err)
            return err;
    }
    for (u = usocks; u != NULL; u = u->next)
        if (u->bound && (vp != NULL ? u->vnode == vp : same_name(u, &name, (size_t) n)))
            break;
    vnode_put(vp);
    if (u == NULL)
        return -ECONNREFUSED;
    if (u->so->type != type)
        return -EPROTOTYPE;
    *out = u;

    return 0;
}

static int unix_bind(struct socket *so, const struct sockaddr *addr, size_t len)
{
    struct usock *u = so->pcb;
    struct sockaddr_un name;
    int n = parse_name(addr, len, &name), err;

    if (n < 0)
        return n;
    if (u->namelen)
        return -EINVAL;
    if (name.sun_path[0] != '\0') {
        err = vfs_create_socket(name.sun_path, 0777 & ~current->umask, &u->vnode);
        if (err)
            return err == -EEXIST ? -EADDRINUSE : err;
    } else {
        for (struct usock *o = usocks; o != NULL; o = o->next)
            if (o->bound && same_name(o, &name, (size_t) n))
                return -EADDRINUSE;
    }
    u->name = name;
    u->namelen = (size_t) n;
    u->bound = 1;

    return 0;
}

static size_t put_name(struct usock *u, void *out)
{
    __b_sa_family_t family = AF_UNIX;

    if (u == NULL || u->namelen == 0) {
        memcpy(out, &family, sizeof(family));
        return sizeof(family);
    }
    memcpy(out, &u->name, u->namelen);

    return u->namelen;
}

static int unix_getname(struct socket *so, struct sockaddr_storage *ss, int peer)
{
    struct usock *u = so->pcb;

    if (!peer)
        return (int) put_name(u, ss);
    if (u->state != U_CONNECTED || u->peer == NULL)
        return -ENOTCONN;

    return (int) put_name(u->peer, ss);
}

/* ---- life cycle ---- */

static void drop_messages(struct usock *u)
{
    doom_queue(u);
    while (u->msgs != NULL) {
        struct umsg *m = u->msgs;

        u->msgs = m->next;
        kfree(m);
    }
    u->msgs_tail = &u->msgs;
    u->msg_bytes = 0;
}

static void unix_close(struct socket *so)
{
    struct usock *u = so->pcb, **link;

    for (link = &usocks; *link != u; link = &(*link)->next)
        ;
    *link = u->next;

    /* Connections nobody accepted: their sockets have no file yet */
    while (u->pending != NULL) {
        struct usock *p = u->pending;

        u->pending = p->pending_next;
        if (p->peer != NULL)
            p->peer->so->err = ECONNRESET;
        sock_free(p->so);
    }
    if (so->type == SOCK_STREAM) {
        if (u->peer != NULL) {
            /* Unread data is lost: the other end must know */
            if (u->rx.len > 0)
                u->peer->so->err = ECONNRESET;
            u->peer->peer = NULL;
            u->peer->state = U_CLOSED;
            sock_wake(u->peer->so);
        }
    } else {
        for (struct usock *o = usocks; o != NULL; o = o->next) {
            if (o->peer != u)
                continue;
            o->peer = NULL;
            o->state = U_IDLE;
            o->so->err = ECONNRESET;
            sock_wake(o->so);
        }
    }
    drop_messages(u);
    ring_free(&u->rx);
    vnode_put(u->vnode);
    kfree(u);
    /* It may have been the last way to reach the sockets of a cycle */
    gc_wanted = 1;
    reap();
}

static struct ucred cred_now(void)
{
    return (struct ucred) { current->pid, current->cred.euid, current->cred.egid };
}

static int unix_getsockopt(struct socket *so, int level, int name, void *val, size_t *len)
{
    struct usock *u = so->pcb;

    if (level != SOL_SOCKET || name != SO_PEERCRED)
        return -ENOPROTOOPT;
    *len = MIN(*len, sizeof(u->other));
    memcpy(val, &u->other, *len);

    return 0;
}

static int unix_pair(struct socket *sa, struct socket *sb)
{
    struct usock *a = sa->pcb, *b = sb->pcb;

    if (sa->type == SOCK_STREAM && (ring_alloc(&a->rx) || ring_alloc(&b->rx)))
        return -ENOBUFS;
    a->peer = b;
    b->peer = a;
    a->state = b->state = U_CONNECTED;
    a->other = b->other = cred_now();

    return 0;
}

static int unix_shutdown(struct socket *so, int how)
{
    struct usock *u = so->pcb;
    int bits = how == SHUT_RDWR ? 3 : 1 << how;

    if (u->state != U_CONNECTED && !(so->type == SOCK_STREAM && u->state == U_CLOSED))
        return -ENOTCONN;
    u->shut |= bits;
    if (so->type == SOCK_STREAM && u->peer != NULL) {
        /* The other end sees the mirror image */
        u->peer->shut |= ((bits & 1) << 1) | (bits >> 1);
        sock_wake(u->peer->so);
    }
    sock_wake(so);

    return 0;
}

/* ---- streams ---- */

static int stream_listen(struct socket *so, int backlog)
{
    struct usock *u = so->pcb;

    if (u->namelen == 0 || (u->state != U_IDLE && u->state != U_LISTEN))
        return -EINVAL;
    u->state = U_LISTEN;
    u->self = cred_now();
    u->backlog = MIN(MAX(backlog, 1), SOMAXCONN);
    sock_wake(so);

    return 0;
}

static int stream_connect(struct socket *so, const struct sockaddr *addr, size_t len, int flags)
{
    struct usock *u = so->pcb, *l, *s, **tail;
    struct socket *server;
    uint32_t start = ticks;
    int err;

    if (u->state == U_CONNECTED || u->state == U_CLOSED)
        return -EISCONN;
    if (u->state == U_LISTEN)
        return -EINVAL;
    for (;;) {
        err = find_name(addr, len, SOCK_STREAM, &l);
        if (err)
            return err;
        if (l->state != U_LISTEN)
            return -ECONNREFUSED;
        if (l->npending < l->backlog)
            break;
        /* Backlog full: wait for an accept (or for the listener to close) */
        err = sock_wait(l->so, flags, start, so->sndtimeo);
        if (err)
            return err;
    }
    server = sock_alloc(AF_UNIX, SOCK_STREAM, 0, &unix_stream_ops);
    if (server == NULL)
        return -ENOMEM;
    s = usock_new(server);
    if (s == NULL) {
        kfree(server);
        return -ENOMEM;
    }
    err = unix_pair(so, server);
    if (err) {
        ring_free(&u->rx);
        sock_free(server);
        return err;
    }
    u->other = l->self;
    s->name = l->name;
    s->namelen = l->namelen;
    for (tail = &l->pending; *tail != NULL; tail = &(*tail)->pending_next)
        ;
    *tail = s;
    l->npending++;
    sock_wake(l->so);

    return 0;
}

static int stream_accept(struct socket *so, struct socket **out, int flags)
{
    struct usock *u = so->pcb, *s;
    uint32_t start = ticks;

    if (u->state != U_LISTEN)
        return -EINVAL;
    while (u->pending == NULL) {
        int err = sock_wait(so, flags, start, so->rcvtimeo);

        if (err)
            return err;
    }
    s = u->pending;
    u->pending = s->pending_next;
    s->pending_next = NULL;
    u->npending--;
    /* A connect may be waiting for room in the backlog */
    sock_wake(so);
    *out = s->so;

    return 0;
}

static ssize_t stream_send(struct socket *so, const void *buf, size_t n, int flags,
                           const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    struct usock *u = so->pcb;
    const uint8_t *in = buf;
    uint32_t start = ticks;
    size_t done = 0;

    (void) len;
    if (addr != NULL)
        return u->state == U_CONNECTED ? -EISCONN : -EOPNOTSUPP;
    if (u->state == U_IDLE || u->state == U_LISTEN)
        return -ENOTCONN;
    while (done < n) {
        size_t put;
        int err;

        /* First, because it may close sockets, the peer too */
        err = check_transit(fds != NULL ? *fds : NULL);
        if (err)
            return err;
        if (u->peer == NULL || (u->shut & (1 << SHUT_WR))) {
            err = sock_error(so);
            return done ? (ssize_t) done : err ? err : -EPIPE;
        }
        put = ring_put(&u->peer->rx, in + done, n - done);
        if (put > 0) {
            if (fds != NULL && *fds != NULL) {
                /* They go with the first bytes */
                struct fdlist *l = *fds, **tail = &u->peer->fds;

                l->pos = u->peer->rx_pos + (uint32_t) (u->peer->rx.len - put);
                l->len = put;
                l->next = NULL;
                while (*tail != NULL)
                    tail = &(*tail)->next;
                *tail = l;
                count_transit(l, 1);
                *fds = NULL;
            }
            done += put;
            sock_wake(u->peer->so);
            continue;
        }
        err = sock_wait(so, flags, start, so->sndtimeo);
        if (err)
            return done ? (ssize_t) done : err;
    }

    return (ssize_t) done;
}

static ssize_t stream_recv(struct socket *so, void *buf, size_t n, int flags,
                           struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    struct usock *u = so->pcb;
    uint32_t start = ticks;
    struct fdlist *l;

    (void) from; (void) fromlen; (void) msg_flags;
    if (u->state == U_IDLE || u->state == U_LISTEN)
        return -EINVAL;
    if (n == 0)
        return 0;
    while (u->rx.len == 0) {
        int err = sock_error(so);

        if (err)
            return err;
        if (u->peer == NULL || (u->shut & (1 << SHUT_RD)))
            return 0;
        err = sock_wait(so, flags, start, so->rcvtimeo);
        if (err)
            return err;
    }
    /* Files come with the first byte they were sent with, and data sent with
       different files is never put together */
    l = u->fds;
    if (l != NULL && l->pos != u->rx_pos) {
        n = MIN(n, (size_t) (l->pos - u->rx_pos));
    } else if (l != NULL) {
        n = MIN(n, l->len);
        if (flags & MSG_PEEK) {
            *fds = fdlist_copy(l);
        } else {
            u->fds = l->next;
            count_transit(l, -1);
            *fds = l;
        }
    }
    n = ring_peek(&u->rx, 0, buf, n);
    if (!(flags & MSG_PEEK)) {
        ring_drop(&u->rx, n);
        u->rx_pos += (uint32_t) n;
        if (u->peer != NULL)
            sock_wake(u->peer->so);
    }

    return (ssize_t) n;
}

static int stream_poll(struct socket *so)
{
    struct usock *u = so->pcb;
    int revents = 0;

    switch (u->state) {
    case U_IDLE:
        return POLLOUT | POLLHUP;
    case U_LISTEN:
        return u->pending != NULL ? POLLIN : 0;
    default:
        break;
    }
    if (u->rx.len > 0 || u->peer == NULL || (u->shut & (1 << SHUT_RD)))
        revents |= POLLIN;
    if (u->peer == NULL || u->shut == 3)
        revents |= POLLHUP;
    if (u->peer == NULL || (u->shut & (1 << SHUT_WR)) || ring_space(&u->peer->rx) > 0)
        revents |= POLLOUT;

    return revents;
}

/* ---- datagrams ---- */

static int dgram_connect(struct socket *so, const struct sockaddr *addr, size_t len, int flags)
{
    struct usock *u = so->pcb, *to;
    int err;

    (void) flags;
    if (len >= sizeof(__b_sa_family_t) && addr->sa_family == AF_UNSPEC) {
        u->peer = NULL;
        u->state = U_IDLE;
        return 0;
    }
    err = find_name(addr, len, SOCK_DGRAM, &to);
    if (err)
        return err;
    if (to->peer != NULL && to->peer != u)
        return -EPERM;          /* it only talks to someone else */
    u->peer = to;
    u->state = U_CONNECTED;

    return 0;
}

/* Whether a message of n bytes can be queued (an empty queue takes any) */
static int dgram_room(struct usock *to, size_t n)
{
    return to->msgs == NULL || to->msg_bytes + n + sizeof(struct umsg) <= to->so->rcvbuf;
}

static ssize_t dgram_send(struct socket *so, const void *buf, size_t n, int flags,
                          const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    struct usock *u = so->pcb, *to;
    uint32_t start = ticks;
    struct umsg *m;
    int err;

    if (n > SOCK_DGRAM_MAX)
        return -EMSGSIZE;
    if (u->shut & (1 << SHUT_WR))
        return -EPIPE;
    for (;;) {
        err = sock_error(so);
        if (!err)
            err = check_transit(fds != NULL ? *fds : NULL);
        if (err)
            return err;
        if (addr != NULL) {
            err = find_name(addr, len, SOCK_DGRAM, &to);
            if (err)
                return err;
            if (to->peer != NULL && to->peer != u)
                return -EPERM;
        } else if (u->peer != NULL) {
            to = u->peer;
        } else {
            return -ENOTCONN;
        }
        if (to->shut & (1 << SHUT_RD))
            return -EPIPE;
        if (dgram_room(to, n))
            break;
        /* The receiver wakes its own queue when it takes a message, and when it closes */
        err = sock_wait(to->so, flags, start, so->sndtimeo);
        if (err)
            return err;
    }
    m = kalloc(sizeof(*m) + n);
    if (m == NULL)
        return -ENOBUFS;
    m->next = NULL;
    m->fds = NULL;
    if (fds != NULL) {
        m->fds = *fds;
        *fds = NULL;
        count_transit(m->fds, 1);
    }
    m->len = n;
    m->fromlen = u->namelen ? put_name(u, &m->from) : 0;
    memcpy(m->data, buf, n);
    *to->msgs_tail = m;
    to->msgs_tail = &m->next;
    to->msg_bytes += n + sizeof(*m);
    sock_wake(to->so);

    return (ssize_t) n;
}

static ssize_t dgram_recv(struct socket *so, void *buf, size_t n, int flags,
                          struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    struct usock *u = so->pcb;
    uint32_t start = ticks;
    struct umsg *m;
    size_t full;

    while (u->msgs == NULL) {
        int err = sock_error(so);

        if (err)
            return err;
        if (u->shut & (1 << SHUT_RD))
            return 0;
        err = sock_wait(so, flags, start, so->rcvtimeo);
        if (err)
            return err;
    }
    m = u->msgs;
    full = m->len;
    if (full > n)
        *msg_flags |= MSG_TRUNC;
    n = MIN(n, full);
    memcpy(buf, m->data, n);
    memcpy(from, &m->from, m->fromlen);
    *fromlen = m->fromlen;
    if ((flags & MSG_PEEK) && m->fds != NULL)
        *fds = fdlist_copy(m->fds);
    if (!(flags & MSG_PEEK)) {
        *fds = m->fds;
        count_transit(m->fds, -1);
        u->msgs = m->next;
        if (u->msgs == NULL)
            u->msgs_tail = &u->msgs;
        u->msg_bytes -= full + sizeof(*m);
        kfree(m);
        sock_wake(so);
    }

    return (ssize_t) ((flags & MSG_TRUNC) ? full : n);
}

static int dgram_poll(struct socket *so)
{
    struct usock *u = so->pcb;
    int revents = 0;

    if (u->msgs != NULL || (u->shut & (1 << SHUT_RD)))
        revents |= POLLIN;
    /* Writable means that a message of a reasonable size will not block */
    if (u->peer == NULL || dgram_room(u->peer, u->peer->so->rcvbuf / 4))
        revents |= POLLOUT;
    if (u->shut == 3)
        revents |= POLLHUP;

    return revents;
}

static int unix_ioctl(struct socket *so, unsigned long request, unsigned long arg)
{
    struct usock *u = so->pcb;
    int n;

    if (request != FIONREAD)
        return -ENOTTY;
    n = so->type == SOCK_STREAM ? (int) u->rx.len : u->msgs != NULL ? (int) u->msgs->len : 0;

    return copy_to_user((void *) arg, &n, sizeof(n));
}

static int no_listen(struct socket *so, int backlog)
{
    (void) so; (void) backlog;
    return -EOPNOTSUPP;
}

static int no_accept(struct socket *so, struct socket **out, int flags)
{
    (void) so; (void) out; (void) flags;
    return -EOPNOTSUPP;
}

const struct sock_ops unix_stream_ops = {
    .create = unix_create,
    .bind = unix_bind,
    .connect = stream_connect,
    .listen = stream_listen,
    .accept = stream_accept,
    .pair = unix_pair,
    .getname = unix_getname,
    .send = stream_send,
    .recv = stream_recv,
    .poll = stream_poll,
    .shutdown = unix_shutdown,
    .getsockopt = unix_getsockopt,
    .ioctl = unix_ioctl,
    .close = unix_close,
};

const struct sock_ops unix_dgram_ops = {
    .create = unix_create,
    .bind = unix_bind,
    .connect = dgram_connect,
    .listen = no_listen,
    .accept = no_accept,
    .pair = unix_pair,
    .getname = unix_getname,
    .send = dgram_send,
    .recv = dgram_recv,
    .poll = dgram_poll,
    .shutdown = unix_shutdown,
    .getsockopt = unix_getsockopt,
    .ioctl = unix_ioctl,
    .close = unix_close,
};

void unix_show(net_print_t out, void *ctx)
{
    static const char *const states[] = { "-", "LISTEN", "CONNECTED", "CLOSED" };

    out(ctx, "%-6s %-10s %8s Path\n", "Type", "State", "RecvQ");
    for (struct usock *u = usocks; u != NULL; u = u->next) {
        int stream = u->so->type == SOCK_STREAM, abstract = u->namelen && u->name.sun_path[0] == '\0';
        char path[sizeof(u->name.sun_path) + 1];

        memcpy(path, u->name.sun_path, sizeof(u->name.sun_path));
        path[sizeof(path) - 1] = '\0';

        out(ctx, "%-6s %-10s %8u %s%s\n", stream ? "stream" : "dgram", states[u->state],
            (unsigned) (stream ? u->rx.len : u->msg_bytes), abstract ? "@" : "",
            path + abstract);
    }
}
