#ifndef NET_NET_H
#define NET_NET_H

#include <include/def.h>

/*
 * TCP/IP stack.
 *
 * Its state is shared by system calls, the interrupt of the network card
 * and the timers. There are no threads to defer work to, so everything
 * runs with interrupts disabled: system calls bracket their work with
 * net_lock/net_unlock, the other two already have them off. Packets go up
 * the stack straight from the interrupt handler.
 *
 * Packets sent to this host go through a queue instead (net_loopback), so
 * that input never nests inside output; net_poll delivers them. It runs
 * at net_unlock, before a process sleeps and at the end of the handlers.
 */

struct pbuf;

/* Interfaces, protocols and drivers; before the first process starts */
void net_init(void);

/* Returns the interrupt state for net_unlock; doesn't nest */
uint32_t net_lock(void);
void net_unlock(uint32_t flags);
/* Delivers the packets this host sent to itself, returns whether there were any */
int net_poll(void);
/* Queues an IP packet sent to this host (owns p) */
int net_loopback(struct pbuf *p);

/* /proc/net/<name> */
enum net_proc { NET_PROC_DEV, NET_PROC_ROUTE, NET_PROC_ARP, NET_PROC_TCP, NET_PROC_UDP, NET_PROC_RAW,
                NET_PROC_UNIX, NET_PROC_COUNT };
extern const char *const net_proc_names[NET_PROC_COUNT];
/* printf-like sink of the generators below */
typedef void (*net_print_t)(void *ctx, const char *fmt, ...);
void net_proc_show(int which, net_print_t out, void *ctx);
void netif_show(net_print_t out, void *ctx);
void route_show(net_print_t out, void *ctx);
void arp_show(net_print_t out, void *ctx);
void udp_show(int type, net_print_t out, void *ctx);
void tcp_show(net_print_t out, void *ctx);
void unix_show(net_print_t out, void *ctx);

#endif
