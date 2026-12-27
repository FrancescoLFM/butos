/*
 * UDP, and raw IP sockets: datagram sockets over IPv4. Raw sockets receive
 * whole packets, IP header included, and send payloads (the header is
 * added by ip_output).
 */

#include <net/net.h>
#include <net/inet.h>
#include <net/netif.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

struct udp_hdr {
    uint16_t sport, dport;
    uint16_t len;
    uint16_t sum;
} __packed;

struct inpcb {
    struct inpcb *next;
    struct socket *so;
    uint32_t laddr, faddr;      /* 0: any, not connected */
    uint16_t lport, fport;
    int auto_laddr;             /* laddr was chosen by connect */
    int shut;                   /* 1 << SHUT_RD, 1 << SHUT_WR */
    struct pbuf *queue, **tail;
    size_t bytes;               /* queued, counted against SO_RCVBUF */
    uint32_t drops;
};

static struct inpcb *pcbs;

static int is_raw(const struct inpcb *pcb)
{
    return pcb->so->type == SOCK_RAW;
}

/* ---- input ---- */

/* Queues p (owned) on pcb */
static void enqueue(struct inpcb *pcb, struct pbuf *p, uint32_t saddr, uint16_t sport)
{
    size_t cost = p->len + sizeof(*p);

    if (pcb->bytes + cost > pcb->so->rcvbuf || (pcb->shut & (1 << SHUT_RD))) {
        pcb->drops++;
        pbuf_free(p);
        return;
    }
    p->saddr = saddr;
    p->sport = sport;
    p->next = NULL;
    *pcb->tail = p;
    pcb->tail = &p->next;
    pcb->bytes += cost;
    sock_wake(pcb->so);
}

/* Whether pcb takes packets from saddr to daddr coming in through ifp */
static int addr_match(const struct inpcb *pcb, const struct pbuf *p, uint32_t saddr, uint32_t daddr)
{
    return (pcb->laddr == 0 || pcb->laddr == daddr || p->broadcast) &&
           (pcb->faddr == 0 || pcb->faddr == saddr) &&
           (pcb->so->bound_if == 0 || p->ifp->index == pcb->so->bound_if);
}

void udp_input(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr;
    struct udp_hdr *udp = (struct udp_hdr *) p->data;
    struct inpcb *best = NULL;
    uint16_t sport, dport;
    int best_score = -1;
    size_t len;

    if (p->len < sizeof(*udp))
        goto drop;
    len = ntohs(udp->len);
    if (len < sizeof(*udp) || len > p->len)
        goto drop;
    p->len = len;
    if (udp->sum != 0 && csum_transport(ip->src, ip->dst, IPPROTO_UDP, udp, len) != 0)
        goto drop;
    sport = udp->sport;
    dport = udp->dport;
    for (struct inpcb *pcb = pcbs; pcb != NULL; pcb = pcb->next) {
        int score;

        if (is_raw(pcb) || pcb->lport != dport || !addr_match(pcb, p, ip->src, ip->dst) ||
            (pcb->fport != 0 && pcb->fport != sport))
            continue;
        if (p->broadcast) {
            /* Everybody listening gets one */
            struct pbuf *c = pbuf_copy(p);

            if (c != NULL) {
                pbuf_pull(c, sizeof(*udp));
                enqueue(pcb, c, ip->src, sport);
            }
            continue;
        }
        score = (pcb->faddr != 0) * 2 + (pcb->laddr != 0);
        if (score > best_score) {
            best = pcb;
            best_score = score;
        }
    }
    if (best == NULL) {
        icmp_error(p, ICMP_UNREACH, ICMP_UNREACH_PORT);
        goto drop;
    }
    pbuf_pull(p, sizeof(*udp));
    enqueue(best, p, ip->src, sport);
    return;
drop:
    pbuf_free(p);
}

int raw_input(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr;
    int n = 0;

    for (struct inpcb *pcb = pcbs; pcb != NULL; pcb = pcb->next) {
        struct pbuf *c;

        if (!is_raw(pcb) || pcb->so->protocol != ip->proto || !addr_match(pcb, p, ip->src, ip->dst))
            continue;
        n++;
        c = pbuf_copy(p);
        if (c != NULL) {
            pbuf_push(c, IP_HLEN(ip));
            enqueue(pcb, c, ip->src, 0);
        }
    }

    return n;
}

void udp_error(uint32_t dst, uint16_t dport, uint32_t src, uint16_t sport, int err)
{
    /* Only connected sockets hear about errors: the others can't tell which send failed */
    for (struct inpcb *pcb = pcbs; pcb != NULL; pcb = pcb->next) {
        if (is_raw(pcb) || pcb->lport != sport || pcb->faddr != dst || pcb->fport != dport ||
            (pcb->laddr != 0 && pcb->laddr != src))
            continue;
        pcb->so->err = err;
        sock_wake(pcb->so);
    }
}

/* ---- sockets ---- */

static int in_create(struct socket *so)
{
    struct inpcb *pcb = kcalloc(1, sizeof(*pcb));
    uint32_t flags;

    if (pcb == NULL)
        return -ENOMEM;
    pcb->so = so;
    pcb->tail = &pcb->queue;
    so->pcb = pcb;
    so->ttl = IP_DEFAULT_TTL;
    flags = net_lock();
    pcb->next = pcbs;
    pcbs = pcb;
    net_unlock(flags);

    return 0;
}

static void in_close(struct socket *so)
{
    struct inpcb *pcb = so->pcb, **link;
    uint32_t flags = net_lock();

    for (link = &pcbs; *link != pcb; link = &(*link)->next)
        ;
    *link = pcb->next;
    net_unlock(flags);
    pbuf_free_list(pcb->queue);
    kfree(pcb);
}

static int port_used(uint16_t port, uint32_t laddr)
{
    for (struct inpcb *pcb = pcbs; pcb != NULL; pcb = pcb->next)
        if (!is_raw(pcb) && pcb->lport == port && (laddr == 0 || pcb->laddr == 0 || pcb->laddr == laddr))
            return 1;

    return 0;
}

/* Gives a UDP socket a port if it has none */
static int autobind(struct inpcb *pcb)
{
    if (is_raw(pcb) || pcb->lport != 0)
        return 0;
    pcb->lport = inet_pick_port(port_used, pcb->laddr);

    return pcb->lport != 0 ? 0 : -EADDRNOTAVAIL;
}

static int in_bind(struct socket *so, const struct sockaddr *addr, size_t len)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) addr;
    struct inpcb *pcb = so->pcb;
    uint32_t laddr = sin->sin_addr.s_addr, flags;
    int err = in_addr_check(addr, len);

    if (err)
        return err;
    if (pcb->lport != 0 || (is_raw(pcb) && pcb->laddr != 0))
        return -EINVAL;
    if (!is_raw(pcb) && !inet_may_bind(sin->sin_port))
        return -EACCES;
    if (laddr != 0 && laddr != htonl(INADDR_BROADCAST) && netif_by_addr(laddr) == NULL)
        return -EADDRNOTAVAIL;
    flags = net_lock();
    if (is_raw(pcb)) {
        pcb->laddr = laddr;
    } else if (sin->sin_port == 0) {
        pcb->laddr = laddr;
        err = autobind(pcb);
    } else {
        for (struct inpcb *o = pcbs; o != NULL && !err; o = o->next)
            if (!is_raw(o) && o->lport == sin->sin_port &&
                (laddr == 0 || o->laddr == 0 || o->laddr == laddr) &&
                !(so->options & o->so->options & SOPT_REUSEADDR))
                err = -EADDRINUSE;
        if (!err) {
            pcb->laddr = laddr;
            pcb->lport = sin->sin_port;
        }
    }
    net_unlock(flags);

    return err;
}

/* Connecting to 0.0.0.0 means this host */
static uint32_t real_dst(uint32_t addr)
{
    return addr ? addr : htonl(INADDR_LOOPBACK);
}

static int in_connect(struct socket *so, const struct sockaddr *addr, size_t len, int mflags)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) addr;
    struct inpcb *pcb = so->pcb;
    struct ip_path path;
    uint32_t dst, flags;
    int err;

    (void) mflags;
    if (addr->sa_family == AF_UNSPEC) {
        if (pcb->auto_laddr)
            pcb->laddr = 0;
        pcb->auto_laddr = 0;
        pcb->faddr = 0;
        pcb->fport = 0;
        return 0;
    }
    err = in_addr_check(addr, len);
    if (err)
        return err;
    dst = real_dst(sin->sin_addr.s_addr);
    if (!is_raw(pcb) && sin->sin_port == 0)
        return -EINVAL;
    flags = net_lock();
    err = ip_route(dst, so->bound_if, &path);
    if (!err && path.broadcast && !(so->options & SOPT_BROADCAST))
        err = -EACCES;
    if (!err)
        err = autobind(pcb);
    if (!err) {
        if (pcb->laddr == 0 || pcb->auto_laddr) {
            pcb->laddr = path.src;
            pcb->auto_laddr = 1;
        }
        pcb->faddr = dst;
        pcb->fport = sin->sin_port;
        so->err = 0;
    }
    net_unlock(flags);

    return err;
}

static int in_getname(struct socket *so, struct sockaddr_storage *ss, int peer)
{
    struct inpcb *pcb = so->pcb;

    if (!peer)
        return in_addr_make(ss, pcb->laddr, pcb->lport);
    if (pcb->faddr == 0)
        return -ENOTCONN;

    return in_addr_make(ss, pcb->faddr, pcb->fport);
}

static int in_send_locked(struct inpcb *pcb, const void *buf, size_t n, uint32_t dst, uint16_t dport)
{
    struct socket *so = pcb->so;
    struct ip_path path;
    struct udp_hdr *udp;
    struct pbuf *p;
    uint32_t src;
    int err = ip_route(dst, so->bound_if, &path);

    if (err)
        return err;
    if (path.broadcast && !(so->options & SOPT_BROADCAST))
        return -EACCES;
    err = autobind(pcb);
    if (err)
        return err;
    src = pcb->laddr ? pcb->laddr : path.src;
    p = pbuf_alloc(n + (is_raw(pcb) ? 0 : sizeof(*udp)));
    if (p == NULL)
        return -ENOBUFS;
    if (is_raw(pcb)) {
        memcpy(p->data, buf, n);
        return ip_output(p, &path, src, dst, so->protocol, so->ttl);
    }
    udp = (struct udp_hdr *) p->data;
    memcpy(udp + 1, buf, n);
    udp->sport = pcb->lport;
    udp->dport = dport;
    udp->len = htons(p->len);
    udp->sum = 0;
    udp->sum = csum_transport(src, dst, IPPROTO_UDP, udp, p->len);
    if (udp->sum == 0)
        udp->sum = 0xFFFF;      /* 0 means no checksum */

    return ip_output(p, &path, src, dst, IPPROTO_UDP, so->ttl);
}

static ssize_t in_send(struct socket *so, const void *buf, size_t n, int mflags,
                       const struct sockaddr *addr, size_t len, struct fdlist **fds)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) addr;
    struct inpcb *pcb = so->pcb;
    uint32_t dst = pcb->faddr, flags;
    uint16_t dport = pcb->fport;
    int err = sock_error(so);

    (void) fds;
    (void) mflags;
    if (err)
        return err;
    if (pcb->shut & (1 << SHUT_WR))
        return -EPIPE;
    if (addr != NULL) {
        err = in_addr_check(addr, len);
        if (err)
            return err;
        dst = real_dst(sin->sin_addr.s_addr);
        dport = sin->sin_port;
        if (!is_raw(pcb) && dport == 0)
            return -EINVAL;
    } else if (dst == 0) {
        return -EDESTADDRREQ;
    }
    if (n > SOCK_DGRAM_MAX - sizeof(struct ip_hdr) - (is_raw(pcb) ? 0 : sizeof(struct udp_hdr)))
        return -EMSGSIZE;
    flags = net_lock();
    err = in_send_locked(pcb, buf, n, dst, dport);
    net_unlock(flags);

    return err ? err : (ssize_t) n;
}

static ssize_t in_recv(struct socket *so, void *buf, size_t n, int mflags,
                       struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds)
{
    struct inpcb *pcb = so->pcb;
    uint32_t start = ticks, flags = net_lock();
    ssize_t ret;
    struct pbuf *p;

    (void) fds;
    while (pcb->queue == NULL) {
        ret = sock_error(so);
        if (ret == 0 && (pcb->shut & (1 << SHUT_RD)))
            goto out;
        if (ret == 0)
            ret = sock_wait(so, mflags, start, so->rcvtimeo);
        if (ret)
            goto out;
    }
    p = pcb->queue;
    if (p->len > n)
        *msg_flags |= MSG_TRUNC;
    memcpy(buf, p->data, MIN(n, p->len));
    ret = (ssize_t) ((mflags & MSG_TRUNC) ? p->len : MIN(n, p->len));
    *fromlen = (size_t) in_addr_make(from, p->saddr, p->sport);
    if (!(mflags & MSG_PEEK)) {
        pcb->queue = p->next;
        if (pcb->queue == NULL)
            pcb->tail = &pcb->queue;
        pcb->bytes -= p->len + sizeof(*p);
        pbuf_free(p);
    }
out:
    net_unlock(flags);

    return ret;
}

static int in_poll(struct socket *so)
{
    struct inpcb *pcb = so->pcb;
    int revents = POLLOUT;

    if (pcb->queue != NULL || (pcb->shut & (1 << SHUT_RD)))
        revents |= POLLIN;
    if (pcb->shut == 3)
        revents |= POLLHUP;

    return revents;
}

static int in_shutdown(struct socket *so, int how)
{
    struct inpcb *pcb = so->pcb;

    if (pcb->faddr == 0)
        return -ENOTCONN;
    pcb->shut |= how == SHUT_RDWR ? 3 : 1 << how;
    sock_wake(so);

    return 0;
}

static int in_ioctl(struct socket *so, unsigned long request, unsigned long arg)
{
    struct inpcb *pcb = so->pcb;
    uint32_t flags;
    int n;

    if (request != FIONREAD)
        return netif_ioctl(request, arg);
    flags = net_lock();
    n = pcb->queue != NULL ? (int) pcb->queue->len : 0;
    net_unlock(flags);

    return copy_to_user((void *) arg, &n, sizeof(n));
}

static int in_listen(struct socket *so, int backlog)
{
    (void) so; (void) backlog;
    return -EOPNOTSUPP;
}

static int in_accept(struct socket *so, struct socket **out, int flags)
{
    (void) so; (void) out; (void) flags;
    return -EOPNOTSUPP;
}

#define DGRAM_OPS { \
    .create = in_create, .bind = in_bind, .connect = in_connect, .listen = in_listen, \
    .accept = in_accept, .getname = in_getname, .send = in_send, .recv = in_recv, .poll = in_poll, \
    .shutdown = in_shutdown, .setsockopt = inet_setsockopt, .getsockopt = inet_getsockopt, \
    .ioctl = in_ioctl, .close = in_close, \
}

const struct sock_ops udp_ops = DGRAM_OPS;
const struct sock_ops raw_ops = DGRAM_OPS;

void udp_show(int type, net_print_t out, void *ctx)
{
    char local[24], remote[24];

    out(ctx, "%-22s %-22s %8s %6s%s\n", "Local", "Remote", "RecvQ", "Drops", type == SOCK_RAW ? "  Proto" : "");
    for (struct inpcb *pcb = pcbs; pcb != NULL; pcb = pcb->next) {
        if (pcb->so->type != type)
            continue;
        out(ctx, "%-22s %-22s %8u %6u", inet_format(local, pcb->laddr, pcb->lport),
            inet_format(remote, pcb->faddr, pcb->fport), (unsigned) pcb->bytes, pcb->drops);
        if (type == SOCK_RAW)
            out(ctx, "  %5d", pcb->so->protocol);
        out(ctx, "\n");
    }
}
