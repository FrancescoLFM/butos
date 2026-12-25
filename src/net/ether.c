/* Ethernet framing and the ARP cache */

#include <net/net.h>
#include <net/netif.h>
#include <net/ip.h>
#include <proc/timer.h>
#include <arch/pit.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/time.h>

#define ETH_IP          0x0800
#define ETH_ARP         0x0806

#define ARP_ENTRIES     64
#define ARP_QUEUE       8               /* packets waiting for an address */
#define ARP_TRIES       3               /* requests, one per second */
#define ARP_LIFETIME    (300 * BUTOS_HZ)
#define ARP_REQUEST     1
#define ARP_REPLY       2

struct eth_hdr {
    uint8_t dst[6], src[6];
    uint16_t type;
} __packed;

struct arp_pkt {
    uint16_t hrd, pro;
    uint8_t hln, pln;
    uint16_t op;
    uint8_t sha[6];
    uint32_t spa;
    uint8_t tha[6];
    uint32_t tpa;
} __packed;

enum arp_state { ARP_FREE, ARP_PENDING, ARP_VALID };

struct arp_entry {
    enum arp_state state;
    struct netif *ifp;
    uint32_t ip;
    uint8_t mac[6];
    uint32_t when;              /* tick of the last answer (or of the creation) */
    int tries;
    struct pbuf *queue;
    int queued;
    struct timer timer;
};

static struct arp_entry cache[ARP_ENTRIES];
static const uint8_t broadcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static int eth_send(struct netif *ifp, struct pbuf *p, const uint8_t *dst, uint16_t type)
{
    struct eth_hdr *eth = pbuf_push(p, sizeof(*eth));

    memcpy(eth->dst, dst, 6);
    memcpy(eth->src, ifp->hwaddr, 6);
    eth->type = htons(type);

    return netif_xmit(ifp, p);
}

/* ---- ARP ---- */

static void arp_send(struct netif *ifp, int op, uint32_t ip, const uint8_t *mac)
{
    struct pbuf *p = pbuf_alloc(sizeof(struct arp_pkt));
    struct arp_pkt *a;

    if (p == NULL)
        return;
    a = (struct arp_pkt *) p->data;
    a->hrd = htons(ARPHRD_ETHER);
    a->pro = htons(ETH_IP);
    a->hln = 6;
    a->pln = 4;
    a->op = htons(op);
    memcpy(a->sha, ifp->hwaddr, 6);
    a->spa = ifp->addr;
    memset(a->tha, 0, 6);
    if (mac != NULL)
        memcpy(a->tha, mac, 6);
    a->tpa = ip;
    eth_send(ifp, p, mac != NULL ? mac : broadcast_mac, ETH_ARP);
}

static struct arp_entry *arp_find(struct netif *ifp, uint32_t ip)
{
    for (int i = 0; i < ARP_ENTRIES; i++)
        if (cache[i].state != ARP_FREE && cache[i].ifp == ifp && cache[i].ip == ip)
            return &cache[i];

    return NULL;
}

static void arp_free(struct arp_entry *e)
{
    timer_cancel(&e->timer);
    pbuf_free_list(e->queue);
    memset(e, 0, sizeof(*e));
}

/* Takes a free entry, or the oldest one */
static struct arp_entry *arp_new(struct netif *ifp, uint32_t ip)
{
    struct arp_entry *e = &cache[0];

    for (int i = 0; i < ARP_ENTRIES; i++) {
        if (cache[i].state == ARP_FREE) {
            e = &cache[i];
            break;
        }
        if ((int32_t) (cache[i].when - e->when) < 0)
            e = &cache[i];
    }
    arp_free(e);
    e->ifp = ifp;
    e->ip = ip;
    e->when = ticks;

    return e;
}

static void arp_timeout(void *arg)
{
    struct arp_entry *e = arg;
    struct pbuf *queue = e->queue;

    if (e->tries < ARP_TRIES) {
        e->tries++;
        arp_send(e->ifp, ARP_REQUEST, e->ip, NULL);
        timer_set(&e->timer, BUTOS_HZ, arp_timeout, e);
        return;
    }
    /* Nobody answers: whoever sent the packets gets an error */
    e->queue = NULL;
    arp_free(e);
    for (struct pbuf *p = queue; p != NULL; p = p->next)
        ip_unreachable((struct ip_hdr *) p->data, EHOSTUNREACH);
    pbuf_free_list(queue);
    net_poll();
}

static void arp_resolved(struct arp_entry *e, const uint8_t *mac)
{
    struct pbuf *p = e->queue;

    timer_cancel(&e->timer);
    memcpy(e->mac, mac, 6);
    e->state = ARP_VALID;
    e->when = ticks;
    e->queue = NULL;
    e->queued = 0;
    while (p != NULL) {
        struct pbuf *next = p->next;

        p->next = NULL;
        eth_send(e->ifp, p, mac, ETH_IP);
        p = next;
    }
}

static void arp_input(struct netif *ifp, struct pbuf *p)
{
    struct arp_pkt *a = (struct arp_pkt *) p->data;
    struct arp_entry *e;

    if (p->len < sizeof(*a) || a->hrd != htons(ARPHRD_ETHER) || a->pro != htons(ETH_IP) || a->hln != 6 ||
        a->pln != 4 || ifp->addr == 0 || a->spa == ifp->addr) {
        pbuf_free(p);
        return;
    }
    if (a->spa != 0) {
        e = arp_find(ifp, a->spa);
        /* Whoever asks for this host is about to talk to it */
        if (e == NULL && a->tpa == ifp->addr)
            e = arp_new(ifp, a->spa);
        if (e != NULL)
            arp_resolved(e, a->sha);
    }
    if (a->op == htons(ARP_REQUEST) && a->tpa == ifp->addr)
        arp_send(ifp, ARP_REPLY, a->spa, a->sha);
    pbuf_free(p);
}

void arp_flush(struct netif *ifp)
{
    for (int i = 0; i < ARP_ENTRIES; i++)
        if (cache[i].state != ARP_FREE && cache[i].ifp == ifp)
            arp_free(&cache[i]);
}

void arp_show(net_print_t out, void *ctx)
{
    out(ctx, "IP address       HW type     Flags       HW address            Mask     Device\n");
    for (int i = 0; i < ARP_ENTRIES; i++) {
        struct arp_entry *e = &cache[i];
        const uint8_t *a = (const uint8_t *) &e->ip, *m = e->mac;
        char ip[16];

        if (e->state == ARP_FREE)
            continue;
        ksnprintf(ip, sizeof(ip), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
        out(ctx, "%-16s 0x1         0x%x         %02x:%02x:%02x:%02x:%02x:%02x     *        %s\n", ip,
            e->state == ARP_VALID ? 2 : 0, m[0], m[1], m[2], m[3], m[4], m[5], e->ifp->name);
    }
}

/* ---- packets ---- */

int ether_output(struct netif *ifp, struct pbuf *p, uint32_t nexthop)
{
    struct arp_entry *e;
    struct pbuf **tail;

    if (nexthop == 0xFFFFFFFFu || (ifp->addr != 0 && nexthop == ifp->bcast))
        return eth_send(ifp, p, broadcast_mac, ETH_IP);
    e = arp_find(ifp, nexthop);
    if (e != NULL && e->state == ARP_VALID) {
        if (ticks - e->when < ARP_LIFETIME)
            return eth_send(ifp, p, e->mac, ETH_IP);
        arp_free(e);
        e = NULL;
    }
    if (e == NULL) {
        e = arp_new(ifp, nexthop);
        e->state = ARP_PENDING;
        e->tries = 1;
        arp_send(ifp, ARP_REQUEST, nexthop, NULL);
        timer_set(&e->timer, BUTOS_HZ, arp_timeout, e);
    }
    if (e->queued >= ARP_QUEUE) {
        /* The oldest packet is the least useful */
        struct pbuf *old = e->queue;

        e->queue = old->next;
        pbuf_free(old);
        e->queued--;
        ifp->tx_dropped++;
    }
    p->next = NULL;
    for (tail = &e->queue; *tail != NULL; tail = &(*tail)->next)
        ;
    *tail = p;
    e->queued++;

    return 0;
}

void ether_input(struct netif *ifp, struct pbuf *p)
{
    struct eth_hdr *eth = (struct eth_hdr *) p->data;
    uint16_t type;

    if (p->len < sizeof(*eth) || !(ifp->flags & IFF_UP)) {
        ifp->rx_dropped++;
        pbuf_free(p);
        return;
    }
    ifp->rx_packets++;
    ifp->rx_bytes += p->len;
    p->ifp = ifp;
    p->broadcast = eth->dst[0] & 1;
    type = ntohs(eth->type);
    pbuf_pull(p, sizeof(*eth));
    if (type == ETH_IP)
        ip_input(p);
    else if (type == ETH_ARP)
        arp_input(ifp, p);
    else
        pbuf_free(p);
}
