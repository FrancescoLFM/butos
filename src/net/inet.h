#ifndef NET_INET_H
#define NET_INET_H

#include <net/socket.h>
#include <net/ip.h>

/* Shared by the internet protocols (inet.c) */

/* First and last port given to sockets that didn't choose one */
#define PORT_EPHEMERAL      32768
#define PORT_EPHEMERAL_END  60999

/* Picks a free local port (network order, 0 if there is none); used tells whether one is taken */
/* Ports below 1024 (network order) are for the superuser */
int inet_may_bind(uint16_t port);
uint16_t inet_pick_port(int (*used)(uint16_t port, uint32_t laddr), uint32_t laddr);
/* Options of every protocol: IP_TTL, SO_BINDTODEVICE */
int inet_setsockopt(struct socket *so, int level, int name, const void *val, size_t len);
int inet_getsockopt(struct socket *so, int level, int name, void *val, size_t *len);
/* "a.b.c.d:port" into buf (at least 24 bytes), returns buf */
char *inet_format(char *buf, uint32_t addr, uint16_t port);

extern const struct sock_ops udp_ops, raw_ops, tcp_ops;

#endif
