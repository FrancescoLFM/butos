/* IPv4: routes, output with fragmentation, input with reassembly */

#include <net/net.h>
#include <net/netif.h>
#include <net/ip.h>
#include <proc/timer.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <libs/random.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/time.h>

#define FRAG_MAX        16              /* datagrams being reassembled */
#define FRAG_TIMEOUT    (30 * BUTOS_HZ)
#define IP_MAXLEN       65535

/* ---- checksums ---- */

uint32_t csum_add(uint32_t sum, const void *data, size_t n)
{
    const uint16_t *w = data;

    for (; n > 1; n -= 2) {
        sum += *w++;
        if (sum & 0x80000000u)
            sum = (sum & 0xFFFF) + (sum >> 16);
    }
    if (n)
        sum += *(const uint8_t *) w;

    return sum;
}

uint16_t csum_fold(uint32_t sum)
{
    sum = (sum & 0xFFFF) + (sum >> 16);
    sum = (sum & 0xFFFF) + (sum >> 16);

    return (uint16_t) ~sum;
}

uint16_t csum_transport(uint32_t src, uint32_t dst, int proto, const void *data, size_t n)
{
    uint32_t sum = csum_add(0, &src, 4);

    sum = csum_add(sum, &dst, 4);
    sum += htons(proto) + htons(n);

    return csum_fold(csum_add(sum, data, n));
}

/* ---- routes ---- */

/* Static routes; those to the networks of the interfaces are implied by their addresses */
struct route {
    struct route *next;
    uint32_t dst, mask, gw;     /* gw 0: directly on ifp */
    struct netif *ifp;
};

static struct route *routes;

static int usable(struct netif *ifp, int bound_if)
{
    return (ifp->flags & IFF_UP) && (bound_if == 0 || ifp->index == bound_if);
}

int ip_route(uint32_t dst, int bound_if, struct ip_path *path)
{
    uint32_t best = 0;

    memset(path, 0, sizeof(*path));
    if (dst == htonl(INADDR_BROADCAST)) {
        for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next) {
            if (!usable(ifp, bound_if) || (ifp->flags & IFF_LOOPBACK))
                continue;
            path->ifp = ifp;
            path->nexthop = dst;
            path->src = ifp->addr;
            path->broadcast = 1;
            return 0;
        }
        return -ENETUNREACH;
    }
    if (netif_by_addr(dst) != NULL) {
        path->ifp = loopback_if;
        path->nexthop = path->src = dst;
        return 0;
    }
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next) {
        if (!usable(ifp, bound_if) || ifp->addr == 0 || ((dst ^ ifp->addr) & ifp->mask))
            continue;
        if (path->ifp == NULL || ntohl(ifp->mask) > best) {
            best = ntohl(ifp->mask);
            path->ifp = ifp;
            path->nexthop = dst;
            path->broadcast = dst == ifp->bcast;
        }
    }
    for (struct route *r = routes; r != NULL; r = r->next) {
        if (!usable(r->ifp, bound_if) || ((dst ^ r->dst) & r->mask))
            continue;
        if (path->ifp == NULL || ntohl(r->mask) > best) {
            best = ntohl(r->mask);
            path->ifp = r->ifp;
            path->nexthop = r->gw ? r->gw : dst;
            path->broadcast = 0;
        }
    }
    if (path->ifp == NULL)
        return -ENETUNREACH;
    path->src = path->ifp->addr;

    return 0;
}

void route_flush(struct netif *ifp)
{
    struct route **link = &routes;

    while (*link != NULL) {
        struct route *r = *link;

        if (r->ifp == ifp) {
            *link = r->next;
            kfree(r);
        } else {
            link = &r->next;
        }
    }
}

static uint32_t sin_addr_of(const struct sockaddr *sa)
{
    return ((const struct sockaddr_in *) sa)->sin_addr.s_addr;
}

static int route_add(uint32_t dst, uint32_t mask, uint32_t gw, struct netif *ifp)
{
    struct ip_path path;
    struct route *r;

    for (r = routes; r != NULL; r = r->next)
        if (r->dst == dst && r->mask == mask && r->gw == gw && (ifp == NULL || r->ifp == ifp))
            return -EEXIST;
    if (gw != 0) {
        /* The gateway must be a neighbour */
        if (ip_route(gw, ifp != NULL ? ifp->index : 0, &path) || path.nexthop != gw ||
            (path.ifp->flags & IFF_LOOPBACK))
            return -ENETUNREACH;
        ifp = path.ifp;
    }
    if (ifp == NULL)
        return -ENODEV;
    if (!(ifp->flags & IFF_UP))
        return -ENETDOWN;
    r = kalloc(sizeof(*r));
    if (r == NULL)
        return -ENOMEM;
    r->dst = dst;
    r->mask = mask;
    r->gw = gw;
    r->ifp = ifp;
    r->next = routes;
    routes = r;

    return 0;
}

static int route_del(uint32_t dst, uint32_t mask, uint32_t gw, struct netif *ifp)
{
    for (struct route **link = &routes; *link != NULL; link = &(*link)->next) {
        struct route *r = *link;

        if (r->dst != dst || r->mask != mask || (gw != 0 && r->gw != gw) || (ifp != NULL && r->ifp != ifp))
            continue;
        *link = r->next;
        kfree(r);
        return 0;
    }

    return -ESRCH;
}

int route_ioctl(unsigned long request, unsigned long arg)
{
    struct netif *ifp = NULL;
    char name[IFNAMSIZ];
    struct rtentry rt;
    uint32_t dst, mask, gw, flags;
    int err;

    if (copy_from_user(&rt, (void *) arg, sizeof(rt)))
        return -EFAULT;
    if (rt.rt_dev != NULL) {
        long n = strncpy_from_user(name, rt.rt_dev, sizeof(name));

        if (n < 0)
            return n == -EFAULT ? -EFAULT : -ENODEV;
        ifp = netif_find(name);
        if (ifp == NULL)
            return -ENODEV;
    }
    if (rt.rt_dst.sa_family != AF_INET)
        return -EAFNOSUPPORT;
    dst = sin_addr_of(&rt.rt_dst);
    mask = (rt.rt_flags & RTF_HOST) ? 0xFFFFFFFFu : sin_addr_of(&rt.rt_genmask);
    gw = (rt.rt_flags & RTF_GATEWAY) ? sin_addr_of(&rt.rt_gateway) : 0;
    if ((dst & ~mask) || (~ntohl(mask) & (~ntohl(mask) + 1)) || ((rt.rt_flags & RTF_GATEWAY) && gw == 0))
        return -EINVAL;
    flags = net_lock();
    err = request == SIOCADDRT ? route_add(dst, mask, gw, ifp) : route_del(dst, mask, gw, ifp);
    net_unlock(flags);

    return err;
}

static void route_line(net_print_t out, void *ctx, struct netif *ifp, uint32_t dst, uint32_t gw, uint32_t mask)
{
    out(ctx, "%s\t%08X\t%08X\t%04X\t0\t0\t0\t%08X\t0\t0\t0\n", ifp->name, dst, gw,
        RTF_UP | (gw ? RTF_GATEWAY : 0) | (mask == 0xFFFFFFFFu ? RTF_HOST : 0), mask);
}

void route_show(net_print_t out, void *ctx)
{
    out(ctx, "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n");
    for (struct route *r = routes; r != NULL; r = r->next)
        route_line(out, ctx, r->ifp, r->dst, r->gw, r->mask);
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next)
        if ((ifp->flags & IFF_UP) && ifp->addr != 0 && !(ifp->flags & IFF_LOOPBACK))
            route_line(out, ctx, ifp, ifp->addr & ifp->mask, 0, ifp->mask);
}

/* ---- output ---- */

static int send_one(struct pbuf *p, const struct ip_path *path, uint32_t src, uint32_t dst, int proto,
                    int ttl, uint16_t id, uint16_t off)
{
    struct ip_hdr *ip = pbuf_push(p, sizeof(*ip));

    ip->vhl = 0x45;
    ip->tos = 0;
    ip->len = htons(p->len);
    ip->id = id;
    ip->off = htons(off);
    ip->ttl = (uint8_t) ttl;
    ip->proto = (uint8_t) proto;
    ip->sum = 0;
    ip->src = src;
    ip->dst = dst;
    ip->sum = csum_fold(csum_add(0, ip, sizeof(*ip)));

    return path->ifp->output(path->ifp, p, path->nexthop);
}

int ip_output(struct pbuf *p, const struct ip_path *path, uint32_t src, uint32_t dst, int proto, int ttl)
{
    static uint16_t next_id;
    size_t room = ((size_t) path->ifp->mtu - sizeof(struct ip_hdr)) & ~7u;
    uint16_t id;
    int err = 0;

    if (next_id == 0)
        next_id = (uint16_t) random_next();
    id = htons(next_id);
    next_id++;
    if (p->len + sizeof(struct ip_hdr) <= (size_t) path->ifp->mtu)
        return send_one(p, path, src, dst, proto, ttl, id, 0);
    if (p->len + sizeof(struct ip_hdr) > IP_MAXLEN) {
        pbuf_free(p);
        return -EMSGSIZE;
    }
    for (size_t off = 0; off < p->len && !err; off += room) {
        size_t n = MIN(room, p->len - off);
        struct pbuf *q = pbuf_alloc(n);

        if (q == NULL) {
            err = -ENOBUFS;
            break;
        }
        memcpy(q->data, p->data + off, n);
        err = send_one(q, path, src, dst, proto, ttl, id,
                       (uint16_t) (off / 8 | (off + n < p->len ? IP_MF : 0)));
    }
    pbuf_free(p);

    return err;
}

/* ---- reassembly ---- */

struct frag {
    int used;
    uint32_t src, dst;
    uint16_t id;
    uint8_t proto;
    struct pbuf *list;          /* sorted, seq is the offset */
    size_t have, total;         /* bytes received, bytes in all (0: last fragment missing) */
    struct timer timer;
};

static struct frag frags[FRAG_MAX];

static void frag_free(struct frag *f)
{
    timer_cancel(&f->timer);
    pbuf_free_list(f->list);
    memset(f, 0, sizeof(*f));
}

static void frag_timeout(void *arg)
{
    frag_free(arg);
}

static struct frag *frag_find(const struct ip_hdr *ip)
{
    struct frag *spare = NULL;

    for (int i = 0; i < FRAG_MAX; i++) {
        struct frag *f = &frags[i];

        if (!f->used)
            spare = f;
        else if (f->src == ip->src && f->dst == ip->dst && f->id == ip->id && f->proto == ip->proto)
            return f;
    }
    if (spare != NULL) {
        spare->used = 1;
        spare->src = ip->src;
        spare->dst = ip->dst;
        spare->id = ip->id;
        spare->proto = ip->proto;
        timer_set(&spare->timer, FRAG_TIMEOUT, frag_timeout, spare);
    }

    return spare;
}

/* Takes a fragment (p->data at its payload), returns the whole datagram when it is complete */
static struct pbuf *reassemble(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->iphdr;
    size_t off = (ntohs(ip->off) & IP_OFFMASK) * 8u, end = off + p->len, hlen;
    int more = (ntohs(ip->off) & IP_MF) != 0;
    struct frag *f = frag_find(ip);
    struct pbuf **link, *whole;

    if (f == NULL || p->len == 0 || (more && p->len % 8) || end + IP_HLEN(ip) > IP_MAXLEN) {
        pbuf_free(p);
        return NULL;
    }
    p->seq = (uint32_t) off;
    for (link = &f->list; *link != NULL && (*link)->seq < off; link = &(*link)->next)
        if ((*link)->seq + (*link)->len > off)
            goto bad;
    if (*link != NULL && (*link)->seq == off && (*link)->len == p->len) {
        pbuf_free(p);           /* duplicate */
        return NULL;
    }
    if ((*link != NULL && end > (*link)->seq) || (f->total && end > f->total) ||
        (!more && (f->total || *link != NULL)))
        goto bad;
    p->next = *link;
    *link = p;
    f->have += p->len;
    if (!more)
        f->total = end;
    if (f->have != f->total)
        return NULL;

    /* No overlaps and as many bytes as needed: there are no holes */
    whole = pbuf_alloc(f->total);
    if (whole != NULL) {
        for (struct pbuf *q = f->list; q != NULL; q = q->next)
            memcpy(whole->data + q->seq, q->data, q->len);
        ip = (struct ip_hdr *) f->list->iphdr;
        hlen = IP_HLEN(ip);
        memcpy(whole->data - hlen, ip, hlen);
        whole->iphdr = whole->data - hlen;
        whole->ifp = p->ifp;
        whole->broadcast = p->broadcast;
        ip = (struct ip_hdr *) whole->iphdr;
        ip->len = htons(hlen + f->total);
        ip->off = 0;
    }
    frag_free(f);

    return whole;

bad:
    /* Overlapping fragments are an error or an attack: drop everything */
    pbuf_free(p);
    frag_free(f);
    return NULL;
}

/* ---- input ---- */

static int is_loopback(uint32_t addr)
{
    return (ntohl(addr) >> 24) == 127;
}

/* Whether a packet is for this host; marks broadcasts */
static int for_us(struct pbuf *p, const struct ip_hdr *ip)
{
    struct netif *ifp = p->ifp;

    if (!(ifp->flags & IFF_LOOPBACK) && (is_loopback(ip->dst) || is_loopback(ip->src)))
        return 0;
    if (ip->dst == htonl(INADDR_BROADCAST) || (ifp->addr != 0 && ip->dst == ifp->bcast)) {
        p->broadcast = 1;
        return 1;
    }
    /* Without an address everything is accepted: DHCP servers may already use the one
       they are offering */
    return netif_by_addr(ip->dst) != NULL || (ifp->addr == 0 && !p->broadcast);
}

void ip_input(struct pbuf *p)
{
    struct ip_hdr *ip = (struct ip_hdr *) p->data;
    size_t hlen, len;
    int raw;

    if (p->len < sizeof(*ip) || (ip->vhl >> 4) != 4)
        goto drop;
    hlen = IP_HLEN(ip);
    len = ntohs(ip->len);
    if (hlen < sizeof(*ip) || len < hlen || len > p->len || csum_fold(csum_add(0, ip, hlen)) != 0) {
        p->ifp->rx_errors++;
        goto drop;
    }
    if (!for_us(p, ip))
        goto drop;              /* no forwarding */
    p->len = len;               /* Ethernet pads short frames */
    p->iphdr = p->data;
    pbuf_pull(p, hlen);
    if (ntohs(ip->off) & (IP_MF | IP_OFFMASK)) {
        p = reassemble(p);
        if (p == NULL)
            return;
        ip = (struct ip_hdr *) p->iphdr;
    }

    raw = raw_input(p);
    switch (ip->proto) {
    case IPPROTO_ICMP:
        icmp_input(p);
        return;
    case IPPROTO_UDP:
        udp_input(p);
        return;
    case IPPROTO_TCP:
        tcp_input(p);
        return;
    default:
        if (!raw)
            icmp_error(p, ICMP_UNREACH, ICMP_UNREACH_PROTO);
        break;
    }
drop:
    pbuf_free(p);
}

void ip_unreachable(const struct ip_hdr *ip, int err)
{
    const uint8_t *l4 = (const uint8_t *) ip + IP_HLEN(ip);
    uint16_t ports[2];
    uint32_t seq;

    if (ntohs(ip->off) & IP_OFFMASK)
        return;
    memcpy(ports, l4, 4);
    memcpy(&seq, l4 + 4, 4);
    if (ip->proto == IPPROTO_UDP)
        udp_error(ip->dst, ports[1], ip->src, ports[0], err);
    else if (ip->proto == IPPROTO_TCP)
        tcp_error(ip->dst, ports[1], ip->src, ports[0], ntohl(seq), err);
}

/* ---- socket addresses ---- */

int in_addr_check(const struct sockaddr *addr, size_t len)
{
    if (len < sizeof(struct sockaddr_in))
        return -EINVAL;

    return addr->sa_family == AF_INET ? 0 : -EAFNOSUPPORT;
}

int in_addr_make(struct sockaddr_storage *ss, uint32_t addr, uint16_t port)
{
    struct sockaddr_in sin;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = addr;
    sin.sin_port = port;
    memcpy(ss, &sin, sizeof(sin));

    return sizeof(sin);
}
