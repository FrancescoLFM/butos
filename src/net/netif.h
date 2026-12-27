#ifndef NET_NETIF_H
#define NET_NETIF_H

#include <include/def.h>
#include <net/pbuf.h>
#include <butos/netif.h>

/* Network interfaces. Internet addresses are always in network byte order */
struct netif {
    struct netif *next;
    char name[IFNAMSIZ];
    int index;                  /* from 1 */
    unsigned flags;             /* IFF_* */
    int mtu;
    uint8_t hwaddr[6];
    uint32_t addr, mask, bcast; /* addr 0: not configured */

    /* Sends an IP packet to a neighbour (owns p): finds its hardware address, calls netif_xmit */
    int (*output)(struct netif *ifp, struct pbuf *p, uint32_t nexthop);
    /* Driver: transmits a frame (owns p), 0 or -errno */
    int (*xmit)(struct netif *ifp, struct pbuf *p);
    void *priv;

    uint32_t rx_packets, rx_bytes, rx_errors, rx_dropped;
    uint32_t tx_packets, tx_bytes, tx_errors, tx_dropped;

    /* SIOCSIFNETEM */
    int netem_loss, netem_delay;
    struct pbuf *netem_held;
};

extern struct netif *netif_list;
extern struct netif *loopback_if;

/* Adds an interface (allocated by the caller, name up to the unit number: "eth" becomes eth0) */
void netif_register(struct netif *ifp, const char *prefix);
struct netif *netif_find(const char *name);
struct netif *netif_by_index(int index);
/* Interface that is up and has this address, also for all of 127.0.0.0/8 */
struct netif *netif_by_addr(uint32_t addr);
/* Counts the frame and hands it to the driver */
int netif_xmit(struct netif *ifp, struct pbuf *p);
/* SIOC* requests of any internet socket, arg is a user pointer */
int netif_ioctl(unsigned long request, unsigned long arg);

/* Ethernet (ether.c): output op, input of a received frame (owns p), ARP cache */
int ether_output(struct netif *ifp, struct pbuf *p, uint32_t nexthop);
void ether_input(struct netif *ifp, struct pbuf *p);
/* Forgets the neighbours of ifp */
void arp_flush(struct netif *ifp);

#endif
