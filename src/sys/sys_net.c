/*
 * Socket system calls: copies buffers and addresses between user memory
 * and the socket layer (net/socket.c). Streams move SOCK_CHUNK bytes at a
 * time, a datagram always goes through in one piece.
 */

#include <sys/syscall.h>
#include <net/socket.h>
#include <net/fdlist.h>
#include <proc/proc.h>
#include <proc/signal.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>

#define IOV_MAX         1024
#define OPTVAL_MAX      256
#define CONTROL_MAX     4096

static struct socket *get_sock(int fd, struct file **fout, long *err)
{
    struct file *f = fd_get(fd);
    struct socket *so = sock_of(f);

    *err = f == NULL ? -EBADF : so == NULL ? -ENOTSOCK : 0;
    if (fout != NULL)
        *fout = f;

    return so;
}

/* MSG_* flags of a call on f */
static int call_flags(struct file *f, int flags)
{
    return (f->flags & O_NONBLOCK) ? flags | MSG_DONTWAIT : flags;
}

static int addr_in(struct sockaddr_storage *ss, const void *uaddr, size_t len)
{
    if (len < sizeof(ss->ss_family) || len > sizeof(*ss))
        return -EINVAL;
    memset(ss, 0, sizeof(*ss));

    return copy_from_user(ss, uaddr, len);
}

/* Copies an address out truncating it to *ulen, which gets its real length */
static int addr_out(void *uaddr, unsigned int *ulen, const struct sockaddr_storage *ss, size_t len)
{
    unsigned int room, real = (unsigned int) len;

    if (uaddr == NULL)
        return 0;
    if (copy_from_user(&room, ulen, sizeof(room)))
        return -EFAULT;
    if ((int) room < 0)
        return -EINVAL;
    if (copy_to_user(uaddr, ss, MIN(room, real)) || copy_to_user(ulen, &real, sizeof(real)))
        return -EFAULT;

    return 0;
}

/* New descriptor for so, which is freed on failure */
static int sock_install(struct socket *so, int flags)
{
    struct file *f = sock_file(so, flags);
    int fd;

    if (f == NULL) {
        sock_free(so);
        return -ENOMEM;
    }
    fd = fd_install(current, f, 0, flags & SOCK_CLOEXEC);
    if (fd < 0)
        file_put(f);

    return fd;
}

static int bad_type_flags(int type)
{
    return type & ~(SOCK_TYPE_MASK | SOCK_NONBLOCK | SOCK_CLOEXEC);
}

long sys_socket(int domain, int type, int protocol)
{
    struct socket *so;
    int err;

    if (bad_type_flags(type))
        return -EINVAL;
    err = sock_create(domain, type & SOCK_TYPE_MASK, protocol, &so);

    return err ? err : sock_install(so, type);
}

long sys_socketpair(int domain, int type, int protocol, int *ufds)
{
    struct socket *a, *b;
    int fds[2], err;

    if (bad_type_flags(type))
        return -EINVAL;
    if (!user_range_ok(ufds, sizeof(fds)))
        return -EFAULT;
    err = sock_create(domain, type & SOCK_TYPE_MASK, protocol, &a);
    if (err)
        return err;
    err = a->ops->pair == NULL ? -EOPNOTSUPP : sock_create(domain, type & SOCK_TYPE_MASK, protocol, &b);
    if (err) {
        sock_free(a);
        return err;
    }
    err = a->ops->pair(a, b);
    if (err) {
        sock_free(a);
        sock_free(b);
        return err;
    }
    fds[0] = sock_install(a, type);
    if (fds[0] < 0) {
        sock_free(b);
        return fds[0];
    }
    fds[1] = sock_install(b, type);
    if (fds[1] < 0) {
        fd_close(current, fds[0]);
        return fds[1];
    }
    if (copy_to_user(ufds, fds, sizeof(fds))) {
        fd_close(current, fds[0]);
        fd_close(current, fds[1]);
        return -EFAULT;
    }

    return 0;
}

long sys_bind(int fd, const void *uaddr, size_t len)
{
    struct sockaddr_storage ss;
    long err;
    struct socket *so = get_sock(fd, NULL, &err);

    if (so == NULL)
        return err;
    err = addr_in(&ss, uaddr, len);

    return err ? err : so->ops->bind(so, (struct sockaddr *) &ss, len);
}

long sys_connect(int fd, const void *uaddr, size_t len)
{
    struct sockaddr_storage ss;
    struct file *f;
    long err;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    err = addr_in(&ss, uaddr, len);

    return err ? err : so->ops->connect(so, (struct sockaddr *) &ss, len, call_flags(f, 0));
}

long sys_listen(int fd, int backlog)
{
    long err;
    struct socket *so = get_sock(fd, NULL, &err);

    return so == NULL ? err : so->ops->listen(so, backlog);
}

long sys_accept(int fd, void *uaddr, unsigned int *ulen, int flags)
{
    struct sockaddr_storage ss;
    struct socket *conn;
    struct file *f;
    long err;
    int newfd, len;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    if (flags & ~(SOCK_NONBLOCK | SOCK_CLOEXEC))
        return -EINVAL;
    err = so->ops->accept(so, &conn, call_flags(f, 0));
    if (err)
        return err;
    newfd = sock_install(conn, flags);
    if (newfd < 0 || uaddr == NULL)
        return newfd;
    memset(&ss, 0, sizeof(ss));
    len = conn->ops->getname(conn, &ss, 1);
    if (len < 0) {
        /* The other end is already gone: only the family is known */
        ss.ss_family = (__b_sa_family_t) conn->domain;
        len = sizeof(ss.ss_family);
    }
    err = addr_out(uaddr, ulen, &ss, (size_t) len);
    if (err) {
        fd_close(current, newfd);
        return err;
    }

    return newfd;
}

static long get_name(int fd, void *uaddr, unsigned int *ulen, int peer)
{
    struct sockaddr_storage ss;
    long err;
    int len;
    struct socket *so = get_sock(fd, NULL, &err);

    if (so == NULL)
        return err;
    if (uaddr == NULL)
        return -EFAULT;
    memset(&ss, 0, sizeof(ss));
    len = so->ops->getname(so, &ss, peer);

    return len < 0 ? len : addr_out(uaddr, ulen, &ss, (size_t) len);
}

long sys_getsockname(int fd, void *uaddr, unsigned int *ulen)
{
    return get_name(fd, uaddr, ulen, 0);
}

long sys_getpeername(int fd, void *uaddr, unsigned int *ulen)
{
    return get_name(fd, uaddr, ulen, 1);
}

/* ---- transfers ---- */

/* Sum of the lengths of iov, checking every range */
static long iov_total(const struct iovec *iov, int count)
{
    unsigned long total = 0;

    for (int i = 0; i < count; i++) {
        if (iov[i].iov_len > 0x7FFFFFFF - total)
            return -EINVAL;
        if (iov[i].iov_len && !user_range_ok(iov[i].iov_base, iov[i].iov_len))
            return -EFAULT;
        total += iov[i].iov_len;
    }

    return (long) total;
}

/* Copies n bytes between kbuf and iov, starting off bytes into it */
static int iov_copy(const struct iovec *iov, int count, size_t off, uint8_t *kbuf, size_t n, int to_user)
{
    for (int i = 0; i < count && n > 0; i++) {
        size_t len = iov[i].iov_len, chunk;
        uint8_t *ubuf;
        int err;

        if (off >= len) {
            off -= len;
            continue;
        }
        ubuf = (uint8_t *) iov[i].iov_base + off;
        chunk = MIN(n, len - off);
        err = to_user ? copy_to_user(ubuf, kbuf, chunk) : copy_from_user(kbuf, ubuf, chunk);
        if (err)
            return err;
        kbuf += chunk;
        n -= chunk;
        off = 0;
    }

    return 0;
}

/* fds: see struct sock_ops; they go with the first bytes */
static long do_send(struct socket *so, const struct iovec *iov, int count, int flags,
                    const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    long total = iov_total(iov, count), done = 0, r;
    uint8_t *kbuf;

    if (total < 0)
        return total;
    if (so->type != SOCK_STREAM && total > SOCK_DGRAM_MAX)
        return -EMSGSIZE;
    kbuf = kalloc((size_t) MIN(MAX(total, 1), SOCK_CHUNK));
    if (kbuf == NULL)
        return -ENOBUFS;
    do {
        size_t n = (size_t) MIN(total - done, SOCK_CHUNK);

        r = iov_copy(iov, count, (size_t) done, kbuf, n, 0);
        if (r == 0)
            r = sock_send(so, kbuf, n, flags, addr, len, fds);
        if (r < 0)
            break;
        done += r;
        if ((size_t) r < n)
            break;
    } while (done < total);
    kfree(kbuf);

    return done ? done : r;
}

static long do_recv(struct socket *so, const struct iovec *iov, int count, int flags,
                    struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    long total = iov_total(iov, count), done = 0, r;
    uint8_t *kbuf;

    if (total < 0)
        return total;
    kbuf = kalloc((size_t) MIN(MAX(total, 1), SOCK_CHUNK));
    if (kbuf == NULL)
        return -ENOBUFS;
    do {
        size_t n = (size_t) MIN(total - done, SOCK_CHUNK);

        r = sock_recv(so, kbuf, n, flags, from, fromlen, msg_flags, fds);
        if (r <= 0)
            break;
        /* With MSG_TRUNC a datagram may be longer than what was copied */
        if (iov_copy(iov, count, (size_t) done, kbuf, MIN((size_t) r, n), 1)) {
            r = -EFAULT;
            break;
        }
        done += r;
        /* What follows may come with other files */
        if (fds != NULL && *fds != NULL)
            break;
    } while (so->type == SOCK_STREAM && (flags & MSG_WAITALL) && !(flags & MSG_PEEK) && done < total);
    kfree(kbuf);

    return done ? done : r;
}

long sys_sendto(int fd, const void *buf, size_t n, int flags, const void *uaddr, size_t len)
{
    struct iovec iov = { (void *) buf, n };
    struct sockaddr_storage ss;
    struct file *f;
    long err;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    if (uaddr != NULL) {
        err = addr_in(&ss, uaddr, len);
        if (err)
            return err;
    }

    return do_send(so, &iov, 1, call_flags(f, flags), uaddr != NULL ? (struct sockaddr *) &ss : NULL, len,
                   NULL);
}

long sys_recvfrom(int fd, void *buf, size_t n, int flags, void *uaddr, unsigned int *ulen)
{
    struct iovec iov = { buf, n };
    struct sockaddr_storage ss;
    size_t len = 0;
    struct file *f;
    long err, r;
    int mf;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    memset(&ss, 0, sizeof(ss));
    r = do_recv(so, &iov, 1, call_flags(f, flags), &ss, &len, &mf, NULL);
    if (r < 0)
        return r;
    err = addr_out(uaddr, ulen, &ss, len);

    return err ? err : r;
}

/* Copies a user msghdr and its iovec array (freed by the caller) */
static int msg_in(const void *umsg, struct msghdr *msg, struct iovec **iov)
{
    if (copy_from_user(msg, umsg, sizeof(*msg)))
        return -EFAULT;
    if (msg->msg_iovlen > IOV_MAX)
        return -EMSGSIZE;
    *iov = kalloc(sizeof(**iov) * MAX(msg->msg_iovlen, 1ul));
    if (*iov == NULL)
        return -ENOMEM;
    if (copy_from_user(*iov, msg->msg_iov, sizeof(**iov) * msg->msg_iovlen)) {
        kfree(*iov);
        return -EFAULT;
    }

    return 0;
}

/* The descriptors in the control messages of a sendmsg, as open files; NULL if there are none */
static int control_in(const struct msghdr *msg, struct fdlist **out)
{
    size_t total = msg->msg_controllen;
    struct fdlist *l;
    uint8_t *buf;
    int err = 0;

    if (total > CONTROL_MAX)
        return -ENOBUFS;
    buf = kalloc(total);
    l = kcalloc(1, sizeof(*l));
    if (buf == NULL || l == NULL)
        err = -ENOBUFS;
    else if (copy_from_user(buf, msg->msg_control, total))
        err = -EFAULT;
    for (size_t off = 0; !err && off + sizeof(struct cmsghdr) <= total;) {
        struct cmsghdr *c = (struct cmsghdr *) (buf + off);
        int *fds = (int *) CMSG_DATA(c), n;

        if (c->cmsg_len < sizeof(*c) || c->cmsg_len > total - off || c->cmsg_level != SOL_SOCKET ||
            c->cmsg_type != SCM_RIGHTS || (c->cmsg_len - sizeof(*c)) % sizeof(int)) {
            err = -EINVAL;
            break;
        }
        n = (int) ((c->cmsg_len - sizeof(*c)) / sizeof(int));
        for (int i = 0; i < n && !err; i++) {
            struct file *f = fd_peek(fds[i]);

            if (f == NULL)
                err = -EBADF;
            else if (l->n == FDLIST_MAX)
                err = -EINVAL;
            else
                l->files[l->n++] = file_get(f);
        }
        off += CMSG_ALIGN(c->cmsg_len);
    }
    kfree(buf);
    if (err || l->n == 0) {
        fdlist_free(l);
        l = NULL;
    }
    *out = l;

    return err;
}

/*
 * New descriptors for the files received, as many as fit in the control
 * buffer of msg and in the table of the process; MSG_CTRUNC tells that some
 * were lost. Frees l (may be NULL) and sets msg->msg_controllen.
 */
static int control_out(struct msghdr *msg, struct fdlist *l, int flags)
{
    struct cmsghdr c = { 0, SOL_SOCKET, SCM_RIGHTS };
    uint8_t *ubuf = msg->msg_control;
    size_t room = ubuf != NULL ? msg->msg_controllen : 0;
    int fds[FDLIST_MAX], n = 0, max = room > sizeof(c) ? (int) ((room - sizeof(c)) / sizeof(int)) : 0;

    msg->msg_controllen = 0;
    if (l == NULL)
        return 0;
    while (n < l->n && n < max) {
        fds[n] = fd_install(current, l->files[n], 0, flags & MSG_CMSG_CLOEXEC);
        if (fds[n] < 0)
            break;
        file_get(l->files[n++]);
    }
    if (n < l->n)
        msg->msg_flags |= MSG_CTRUNC;
    fdlist_free(l);
    if (n == 0)
        return 0;
    c.cmsg_len = CMSG_LEN((size_t) n * sizeof(int));
    if (copy_to_user(ubuf, &c, sizeof(c)) || copy_to_user(ubuf + sizeof(c), fds, (size_t) n * sizeof(int))) {
        while (n > 0)
            fd_close(current, fds[--n]);
        return -EFAULT;
    }
    msg->msg_controllen = c.cmsg_len;

    return 0;
}

long sys_sendmsg(int fd, const void *umsg, int flags)
{
    struct fdlist *fds = NULL;
    struct sockaddr_storage ss;
    struct sockaddr *addr = NULL;
    struct msghdr msg;
    struct iovec *iov;
    struct file *f;
    long err;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    err = msg_in(umsg, &msg, &iov);
    if (err)
        return err;
    if (msg.msg_control != NULL && msg.msg_controllen > 0) {
        err = so->domain == AF_UNIX ? control_in(&msg, &fds) : -EOPNOTSUPP;
    }
    if (!err && msg.msg_name != NULL && msg.msg_namelen > 0) {
        err = addr_in(&ss, msg.msg_name, msg.msg_namelen);
        addr = (struct sockaddr *) &ss;
    }
    if (!err)
        err = do_send(so, iov, (int) msg.msg_iovlen, call_flags(f, flags), addr, msg.msg_namelen, &fds);
    /* Not taken: nothing was sent */
    fdlist_free(fds);
    kfree(iov);

    return err;
}

long sys_recvmsg(int fd, void *umsg, int flags)
{
    struct fdlist *fds = NULL;
    struct sockaddr_storage ss;
    struct msghdr msg;
    struct iovec *iov;
    size_t len = 0;
    struct file *f;
    long err, r;
    struct socket *so = get_sock(fd, &f, &err);

    if (so == NULL)
        return err;
    err = msg_in(umsg, &msg, &iov);
    if (err)
        return err;
    memset(&ss, 0, sizeof(ss));
    msg.msg_flags = 0;
    r = do_recv(so, iov, (int) msg.msg_iovlen, call_flags(f, flags), &ss, &len, &msg.msg_flags, &fds);
    kfree(iov);
    if (r < 0) {
        fdlist_free(fds);
        return r;
    }
    if (msg.msg_name != NULL) {
        if (copy_to_user(msg.msg_name, &ss, MIN((size_t) msg.msg_namelen, len))) {
            fdlist_free(fds);
            return -EFAULT;
        }
        msg.msg_namelen = (__b_socklen_t) len;
    }
    err = control_out(&msg, fds, flags);
    if (err)
        return err;

    return copy_to_user(umsg, &msg, sizeof(msg)) ? -EFAULT : r;
}

long sock_readv(struct file *f, const struct iovec *iov, int count)
{
    return do_recv(sock_of(f), iov, count, call_flags(f, 0), NULL, NULL, NULL, NULL);
}

long sock_writev(struct file *f, const struct iovec *iov, int count)
{
    return do_send(sock_of(f), iov, count, call_flags(f, 0), NULL, 0, NULL);
}

long sys_shutdown(int fd, int how)
{
    long err;
    struct socket *so = get_sock(fd, NULL, &err);

    if (so == NULL)
        return err;
    if (how < SHUT_RD || how > SHUT_RDWR)
        return -EINVAL;

    return so->ops->shutdown(so, how);
}

long sys_setsockopt(int fd, int level, int name, const void *uval, size_t len)
{
    uint32_t val[OPTVAL_MAX / 4];
    long err;
    struct socket *so = get_sock(fd, NULL, &err);

    if (so == NULL)
        return err;
    if (len > sizeof(val))
        return -EINVAL;
    if (copy_from_user(val, uval, len))
        return -EFAULT;

    return sock_setsockopt(so, level, name, val, len);
}

long sys_getsockopt(int fd, int level, int name, void *uval, unsigned int *ulen)
{
    uint32_t val[OPTVAL_MAX / 4];
    unsigned int ulen_in;
    size_t len;
    long err;
    struct socket *so = get_sock(fd, NULL, &err);

    if (so == NULL)
        return err;
    if (copy_from_user(&ulen_in, ulen, sizeof(ulen_in)))
        return -EFAULT;
    len = MIN((size_t) ulen_in, sizeof(val));
    err = sock_getsockopt(so, level, name, val, &len);
    if (err)
        return err;
    ulen_in = (unsigned int) len;
    if (copy_to_user(uval, val, len) || copy_to_user(ulen, &ulen_in, sizeof(ulen_in)))
        return -EFAULT;

    return 0;
}
