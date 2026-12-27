#ifndef NET_PBUF_H
#define NET_PBUF_H

#include <include/def.h>

struct netif;

/*
 * Packet buffer: one contiguous packet. data moves forward as the input path
 * strips headers and backward as the output path prepends them. Whoever is
 * given a pbuf owns it and must free it or pass it on.
 */
struct pbuf {
    struct pbuf *next;          /* link of whatever queue it is in */
    uint8_t *data;
    size_t len;
    size_t size;                /* capacity of buf */
    struct netif *ifp;          /* input: interface it came from */
    uint8_t *iphdr;             /* input: IP header, valid from ip_input on */
    int broadcast;              /* input: sent to more than one host */
    uint32_t saddr;             /* datagram sockets: sender (network order) */
    uint16_t sport;
    uint32_t seq;               /* TCP out of order queue */
    int fin;
    uint8_t buf[] __aligned(16);
};

/* Room left before the data: Ethernet, IP and TCP headers with options */
#define PBUF_HEADROOM   128

/* n bytes of data (not initialized) with PBUF_HEADROOM bytes before them; NULL if out of memory */
struct pbuf *pbuf_alloc(size_t n);
void pbuf_free(struct pbuf *p);
void pbuf_free_list(struct pbuf *p);
/* Copy with its own data (and header pointer) */
struct pbuf *pbuf_copy(const struct pbuf *p);
/* Grows the packet at the front by n bytes, returns the new start */
void *pbuf_push(struct pbuf *p, size_t n);
/* Drops n bytes from the front */
void pbuf_pull(struct pbuf *p, size_t n);

#endif
