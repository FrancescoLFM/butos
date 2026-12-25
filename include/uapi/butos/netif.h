#ifndef _BUTOS_NETIF_H
#define _BUTOS_NETIF_H

#include <butos/socket.h>

/* Network interfaces and routes, configured with ioctl on any AF_INET socket
   (same numbers and structures as Linux) */

#define IFNAMSIZ        16

#define IFF_UP          0x1
#define IFF_BROADCAST   0x2
#define IFF_LOOPBACK    0x8
#define IFF_RUNNING     0x40
#define IFF_MULTICAST   0x1000

#define ARPHRD_ETHER    1
#define ARPHRD_LOOPBACK 772

struct ifreq {
    char ifr_name[IFNAMSIZ];
    union {
        struct sockaddr ifru_addr;
        struct sockaddr ifru_netmask;
        struct sockaddr ifru_broadaddr;
        struct sockaddr ifru_hwaddr;
        short           ifru_flags;
        int             ifru_ivalue;
        int             ifru_mtu;
        int             ifru_netem[2];
    } ifr_ifru;
};
#define ifr_addr        ifr_ifru.ifru_addr
#define ifr_netmask     ifr_ifru.ifru_netmask
#define ifr_broadaddr   ifr_ifru.ifru_broadaddr
#define ifr_hwaddr      ifr_ifru.ifru_hwaddr
#define ifr_flags       ifr_ifru.ifru_flags
#define ifr_ifindex     ifr_ifru.ifru_ivalue
#define ifr_mtu         ifr_ifru.ifru_mtu
#define ifr_netem       ifr_ifru.ifru_netem

struct ifconf {
    int ifc_len;                /* bytes of the buffer, then bytes filled */
    union {
        char         *ifcu_buf;
        struct ifreq *ifcu_req;
    } ifc_ifcu;
};
#define ifc_buf         ifc_ifcu.ifcu_buf
#define ifc_req         ifc_ifcu.ifcu_req

#define RTF_UP          0x1
#define RTF_GATEWAY     0x2
#define RTF_HOST        0x4

struct rtentry {
    unsigned long   rt_pad1;
    struct sockaddr rt_dst;
    struct sockaddr rt_gateway;
    struct sockaddr rt_genmask;
    unsigned short  rt_flags;
    short           rt_pad2;
    unsigned long   rt_pad3;
    void           *rt_pad4;
    short           rt_metric;
    char           *rt_dev;     /* interface name, may be NULL */
    unsigned long   rt_mtu;
    unsigned long   rt_window;
    unsigned short  rt_irtt;
};

#define SIOCADDRT       0x890B  /* struct rtentry * */
#define SIOCDELRT       0x890C
#define SIOCGIFNAME     0x8910  /* struct ifreq *: name of ifr_ifindex */
#define SIOCGIFCONF     0x8912  /* struct ifconf *: every interface */
#define SIOCGIFFLAGS    0x8913  /* struct ifreq * from here on */
#define SIOCSIFFLAGS    0x8914
#define SIOCGIFADDR     0x8915
#define SIOCSIFADDR     0x8916  /* also brings the interface up; 0.0.0.0 removes the address */
#define SIOCGIFBRDADDR  0x8919
#define SIOCSIFBRDADDR  0x891A
#define SIOCGIFNETMASK  0x891B
#define SIOCSIFNETMASK  0x891C
#define SIOCGIFMTU      0x8921
#define SIOCSIFMTU      0x8922
#define SIOCGIFHWADDR   0x8927
#define SIOCGIFINDEX    0x8933

/* Butos extension, for testing: ifr_netem[0] percent of the packets sent are dropped and
   ifr_netem[1] percent are delayed until after the next one */
#define SIOCSIFNETEM    0x89F0
#define SIOCGIFNETEM    0x89F1

#endif
