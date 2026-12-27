#ifndef NET_IP_H
#define NET_IP_H

#include <include/def.h>
#include <net/byteorder.h>
#include <net/pbuf.h>
#include <butos/in.h>

struct netif;

struct ip_hdr {
    uint8_t  vhl;               /* version << 4 | header length in words */
    uint8_t  tos;
    uint16_t len;
    uint16_t id;
    uint16_t off;               /* IP_DF, IP_MF, offset / 8 */
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t sum;
    uint32_t src, dst;
} __packed;

#define IP_DF           0x4000
#define IP_MF           0x2000
#define IP_OFFMASK      0x1FFF
#define IP_HLEN(ip)     (((ip)->vhl & 15) * 4u)
#define IP_DEFAULT_TTL  64

#define ICMP_ECHOREPLY      0
#define ICMP_UNREACH        3
#define ICMP_ECHO           8
#define ICMP_TIMXCEED       11
#define ICMP_UNREACH_NET    0
#define ICMP_UNREACH_HOST   1
#define ICMP_UNREACH_PROTO  2
#define ICMP_UNREACH_PORT   3

/* Way to a destination */
struct ip_path {
    struct netif *ifp;
    uint32_t nexthop;
    uint32_t src;               /* address of ifp, to use if the socket has none */
    int broadcast;
};

/* 0, -ENETUNREACH; bound_if restricts it to an interface (0: any) */
int ip_route(uint32_t dst, int bound_if, struct ip_path *path);
/* Sends p (the payload, owned) with an IP header, fragmenting it as needed: 0 or -errno */
int ip_output(struct pbuf *p, const struct ip_path *path, uint32_t src, uint32_t dst, int proto, int ttl);
/* Packet received from an interface, p->ifp is set (owns p) */
void ip_input(struct pbuf *p);
/* The interface has no address anymore, or is down: its static routes go away */
void route_flush(struct netif *ifp);
int route_ioctl(unsigned long request, unsigned long arg);

/* Internet checksum: sums can be chained, only the last block may have an odd length */
uint32_t csum_add(uint32_t sum, const void *data, size_t n);
uint16_t csum_fold(uint32_t sum);
/* Folded checksum of a TCP or UDP segment with its pseudo header: 0 if the one it contains is right */
uint16_t csum_transport(uint32_t src, uint32_t dst, int proto, const void *data, size_t n);

/* Upper protocols: p->data is their header, p->iphdr the IP one (they own p) */
void icmp_input(struct pbuf *p);
void udp_input(struct pbuf *p);
void tcp_input(struct pbuf *p);
/* Copies p to the raw sockets that want it, returns how many */
int raw_input(struct pbuf *p);
/* Reports an error about the packet p (p->iphdr valid, still owned by the caller) */
void icmp_error(struct pbuf *p, int type, int code);
/* An error (positive errno) about a packet sent by this host: ip is its header,
   followed by at least 8 bytes of payload */
void ip_unreachable(const struct ip_hdr *ip, int err);
void udp_error(uint32_t dst, uint16_t dport, uint32_t src, uint16_t sport, int err);
void tcp_error(uint32_t dst, uint16_t dport, uint32_t src, uint16_t sport, uint32_t seq, int err);

/* Checks a struct sockaddr_in: 0 or -errno */
int in_addr_check(const struct sockaddr *addr, size_t len);
/* Fills *ss, returns the length */
int in_addr_make(struct sockaddr_storage *ss, uint32_t addr, uint16_t port);

#endif
