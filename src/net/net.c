#include <net/net.h>
#include <net/netif.h>
#include <net/ip.h>
#include <drivers/e1000.h>
#include <arch/cpu.h>
#include <butos/errno.h>
#include <butos/in.h>
#include <butos/socket.h>

/* Packets this host sent to itself and didn't process yet */
#define LOOP_MAX    1024

static struct pbuf *loop_head, **loop_tail = &loop_head;
static int loop_len;
static int polling;

uint32_t net_lock(void)
{
    return irq_save();
}

void net_unlock(uint32_t flags)
{
    net_poll();
    irq_restore(flags);
}

int net_loopback(struct pbuf *p)
{
    if (loop_len >= LOOP_MAX) {
        pbuf_free(p);
        return -ENOBUFS;
    }
    p->next = NULL;
    *loop_tail = p;
    loop_tail = &p->next;
    loop_len++;

    return 0;
}

int net_poll(void)
{
    uint32_t flags = irq_save();
    int done = 0;

    /* Answers to these packets end up in the queue again, not in a nested call */
    if (!polling) {
        polling = 1;
        while (loop_head != NULL) {
            struct pbuf *p = loop_head;

            loop_head = p->next;
            if (loop_head == NULL)
                loop_tail = &loop_head;
            loop_len--;
            p->next = NULL;
            loopback_if->rx_packets++;
            loopback_if->rx_bytes += p->len;
            p->ifp = loopback_if;
            ip_input(p);
            done = 1;
        }
        polling = 0;
    }
    irq_restore(flags);

    return done;
}

/* ---- loopback interface ---- */

static int lo_output(struct netif *ifp, struct pbuf *p, uint32_t nexthop)
{
    (void) nexthop;
    return netif_xmit(ifp, p);
}

static int lo_xmit(struct netif *ifp, struct pbuf *p)
{
    (void) ifp;
    return net_loopback(p);
}

static struct netif lo = {
    .flags = IFF_UP | IFF_LOOPBACK | IFF_RUNNING,
    .mtu = 1500,
    .output = lo_output,
    .xmit = lo_xmit,
};

void net_init(void)
{
    lo.addr = htonl(INADDR_LOOPBACK);
    lo.mask = htonl(0xFF000000u);
    lo.bcast = htonl(0x7FFFFFFFu);
    netif_register(&lo, "lo");
    e1000_init();
}

/* ---- /proc/net ---- */

const char *const net_proc_names[NET_PROC_COUNT] = { "dev", "route", "arp", "tcp", "udp", "raw", "unix" };

void net_proc_show(int which, net_print_t out, void *ctx)
{
    uint32_t flags = net_lock();

    switch (which) {
    case NET_PROC_DEV:
        netif_show(out, ctx);
        break;
    case NET_PROC_ROUTE:
        route_show(out, ctx);
        break;
    case NET_PROC_ARP:
        arp_show(out, ctx);
        break;
    case NET_PROC_TCP:
        tcp_show(out, ctx);
        break;
    case NET_PROC_UDP:
        udp_show(SOCK_DGRAM, out, ctx);
        break;
    case NET_PROC_RAW:
        udp_show(SOCK_RAW, out, ctx);
        break;
    case NET_PROC_UNIX:
        unix_show(out, ctx);
        break;
    default:
        break;
    }
    net_unlock(flags);
}
