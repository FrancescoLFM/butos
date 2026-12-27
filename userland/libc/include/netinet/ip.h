#ifndef _NETINET_IP_H
#define _NETINET_IP_H

#include <netinet/in.h>

#define IPVERSION   4
#define IPDEFTTL    64
#define IP_MAXPACKET 65535
#define IP_DF       0x4000
#define IP_MF       0x2000
#define IP_OFFMASK  0x1FFF

struct ip {
    unsigned char  ip_hl:4, ip_v:4;
    unsigned char  ip_tos;
    unsigned short ip_len;
    unsigned short ip_id;
    unsigned short ip_off;
    unsigned char  ip_ttl;
    unsigned char  ip_p;
    unsigned short ip_sum;
    struct in_addr ip_src, ip_dst;
};

#endif
