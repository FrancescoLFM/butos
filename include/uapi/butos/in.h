#ifndef _BUTOS_IN_H
#define _BUTOS_IN_H

#include <butos/socket.h>

/* Internet addresses, protocols and options (same values as Linux) */

struct in_addr {
    unsigned int s_addr;        /* network byte order */
};

struct sockaddr_in {
    __b_sa_family_t sin_family;
    unsigned short  sin_port;   /* network byte order */
    struct in_addr  sin_addr;
    unsigned char   sin_zero[8];
};

/* Host byte order */
#define INADDR_ANY          0x00000000u
#define INADDR_LOOPBACK     0x7F000001u
#define INADDR_BROADCAST    0xFFFFFFFFu
#define INADDR_NONE         0xFFFFFFFFu

#define IPPROTO_IP          0
#define IPPROTO_ICMP        1
#define IPPROTO_TCP         6
#define IPPROTO_UDP         17
#define IPPROTO_RAW         255

/* Level IPPROTO_IP */
#define IP_TOS              1   /* accepted, ignored */
#define IP_TTL              2
/* Not implemented: there is no multicast */
#define IP_MULTICAST_IF     32
#define IP_MULTICAST_TTL    33
#define IP_MULTICAST_LOOP   34
#define IP_ADD_MEMBERSHIP   35
#define IP_DROP_MEMBERSHIP  36

struct ip_mreq {
    struct in_addr  imr_multiaddr;
    struct in_addr  imr_interface;
};

/* Level IPPROTO_TCP */
#define TCP_NODELAY         1
#define TCP_MAXSEG          2   /* read only */
#define TCP_KEEPIDLE        4   /* seconds */
#define TCP_KEEPINTVL       5   /* seconds */
#define TCP_KEEPCNT         6

#endif
