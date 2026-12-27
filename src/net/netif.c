#include <net/net.h>
#include <net/netif.h>
#include <net/ip.h>
#include <proc/cred.h>
#include <proc/timer.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <libs/print.h>
#include <libs/random.h>
#include <libs/string.h>
#include <butos/errno.h>

struct netif *netif_list;
struct netif *loopback_if;
static struct timer netem_timer;

void netif_register(struct netif *ifp, const char *prefix)
{
    struct netif **tail = &netif_list;
    size_t n = strlen(prefix);
    int unit = 0;

    for (; *tail != NULL; tail = &(*tail)->next) {
        ifp->index = (*tail)->index;
        if (!strncmp((*tail)->name, prefix, n))
            unit++;
    }
    ifp->index++;
    if (ifp->flags & IFF_LOOPBACK) {
        ksnprintf(ifp->name, sizeof(ifp->name), "%s", prefix);
        loopback_if = ifp;
    } else {
        ksnprintf(ifp->name, sizeof(ifp->name), "%s%d", prefix, unit);
    }
    *tail = ifp;
}

struct netif *netif_find(const char *name)
{
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next)
        if (!strcmp(ifp->name, name))
            return ifp;

    return NULL;
}

struct netif *netif_by_index(int index)
{
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next)
        if (ifp->index == index)
            return ifp;

    return NULL;
}

struct netif *netif_by_addr(uint32_t addr)
{
    if (addr == 0)
        return NULL;
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next) {
        if (!(ifp->flags & IFF_UP) || ifp->addr == 0)
            continue;
        if (ifp->addr == addr)
            return ifp;
        if ((ifp->flags & IFF_LOOPBACK) && ((addr ^ ifp->addr) & ifp->mask) == 0)
            return ifp;
    }

    return NULL;
}

/* ---- transmission ---- */

static int percent(int p)
{
    return p > 0 && (int) (random_next() % 100) < p;
}

static void netem_release(struct netif *ifp)
{
    struct pbuf *p = ifp->netem_held;

    ifp->netem_held = NULL;
    if (p != NULL)
        ifp->xmit(ifp, p);
}

/* No other packet came after the delayed ones */
static void netem_timeout(void *arg)
{
    (void) arg;
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next)
        netem_release(ifp);
    net_poll();
}

int netif_xmit(struct netif *ifp, struct pbuf *p)
{
    int err;

    if (!(ifp->flags & IFF_UP)) {
        pbuf_free(p);
        return -ENETDOWN;
    }
    ifp->tx_packets++;
    ifp->tx_bytes += p->len;
    if (percent(ifp->netem_loss)) {
        ifp->tx_dropped++;
        pbuf_free(p);
        return 0;
    }
    if (ifp->netem_held == NULL && percent(ifp->netem_delay)) {
        ifp->netem_held = p;
        timer_set(&netem_timer, 3, netem_timeout, NULL);
        return 0;
    }
    err = ifp->xmit(ifp, p);
    netem_release(ifp);

    return err;
}

/* ---- configuration ---- */

static uint32_t get_in(const struct sockaddr *sa)
{
    return ((const struct sockaddr_in *) sa)->sin_addr.s_addr;
}

static void put_in(struct sockaddr *sa, uint32_t addr)
{
    struct sockaddr_in *sin = (struct sockaddr_in *) sa;

    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = addr;
}

/* Mask of the class of an address, when none was given */
static uint32_t class_mask(uint32_t addr)
{
    uint8_t first = (uint8_t) (ntohl(addr) >> 24);

    return first < 128 ? htonl(0xFF000000u) : first < 192 ? htonl(0xFFFF0000u) : htonl(0xFFFFFF00u);
}

static void if_down(struct netif *ifp)
{
    ifp->flags &= ~(unsigned) IFF_UP;
    route_flush(ifp);
    arp_flush(ifp);
}

static int set_addr(struct netif *ifp, uint32_t addr)
{
    arp_flush(ifp);
    if (addr == 0) {
        route_flush(ifp);
        ifp->addr = ifp->mask = ifp->bcast = 0;
        return 0;
    }
    ifp->addr = addr;
    ifp->mask = class_mask(addr);
    ifp->bcast = addr | ~ifp->mask;
    ifp->flags |= IFF_UP;

    return 0;
}

static int set_mask(struct netif *ifp, uint32_t mask)
{
    uint32_t inv = ~ntohl(mask);

    if (ifp->addr == 0)
        return -EADDRNOTAVAIL;
    if (inv & (inv + 1))
        return -EINVAL;         /* holes */
    ifp->mask = mask;
    ifp->bcast = ifp->addr | ~mask;

    return 0;
}

static int ifconf(unsigned long arg)
{
    struct ifconf ifc;
    struct ifreq ifr;
    int used = 0;

    if (copy_from_user(&ifc, (void *) arg, sizeof(ifc)))
        return -EFAULT;
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next) {
        if (ifc.ifc_buf != NULL) {
            if (used + (int) sizeof(ifr) > ifc.ifc_len)
                break;
            memset(&ifr, 0, sizeof(ifr));
            strcpy(ifr.ifr_name, ifp->name);
            put_in(&ifr.ifr_addr, ifp->addr);
            if (copy_to_user(ifc.ifc_buf + used, &ifr, sizeof(ifr)))
                return -EFAULT;
        }
        used += (int) sizeof(ifr);
    }
    ifc.ifc_len = used;

    return copy_to_user((void *) arg, &ifc, sizeof(ifc));
}

/* Requests that change the configuration */
static int is_setting(unsigned long request)
{
    switch (request) {
    case SIOCADDRT:
    case SIOCDELRT:
    case SIOCSIFFLAGS:
    case SIOCSIFADDR:
    case SIOCSIFNETMASK:
    case SIOCSIFBRDADDR:
    case SIOCSIFMTU:
    case SIOCSIFNETEM:
        return 1;
    default:
        return 0;
    }
}

static int if_request(struct netif *ifp, unsigned long request, struct ifreq *ifr)
{
    switch (request) {
    case SIOCGIFFLAGS:
        ifr->ifr_flags = (short) ifp->flags;
        return 0;
    case SIOCSIFFLAGS:
        if (ifr->ifr_flags & IFF_UP)
            ifp->flags |= IFF_UP;
        else
            if_down(ifp);
        return 0;
    case SIOCGIFADDR:
    case SIOCGIFNETMASK:
    case SIOCGIFBRDADDR:
        if (ifp->addr == 0)
            return -EADDRNOTAVAIL;
        put_in(&ifr->ifr_addr, request == SIOCGIFADDR ? ifp->addr :
                               request == SIOCGIFNETMASK ? ifp->mask : ifp->bcast);
        return 0;
    case SIOCSIFADDR:
    case SIOCSIFNETMASK:
    case SIOCSIFBRDADDR:
        if (ifr->ifr_addr.sa_family != AF_INET)
            return -EAFNOSUPPORT;
        if (request == SIOCSIFADDR)
            return set_addr(ifp, get_in(&ifr->ifr_addr));
        if (request == SIOCSIFNETMASK)
            return set_mask(ifp, get_in(&ifr->ifr_addr));
        ifp->bcast = get_in(&ifr->ifr_addr);
        return 0;
    case SIOCGIFMTU:
        ifr->ifr_mtu = ifp->mtu;
        return 0;
    case SIOCSIFMTU:
        if (ifr->ifr_mtu < 576 || ifr->ifr_mtu > 1500)
            return -EINVAL;
        ifp->mtu = ifr->ifr_mtu;
        return 0;
    case SIOCGIFHWADDR:
        memset(&ifr->ifr_hwaddr, 0, sizeof(ifr->ifr_hwaddr));
        ifr->ifr_hwaddr.sa_family = (ifp->flags & IFF_LOOPBACK) ? ARPHRD_LOOPBACK : ARPHRD_ETHER;
        memcpy(ifr->ifr_hwaddr.sa_data, ifp->hwaddr, sizeof(ifp->hwaddr));
        return 0;
    case SIOCGIFINDEX:
        ifr->ifr_ifindex = ifp->index;
        return 0;
    case SIOCGIFNETEM:
        ifr->ifr_netem[0] = ifp->netem_loss;
        ifr->ifr_netem[1] = ifp->netem_delay;
        return 0;
    case SIOCSIFNETEM:
        if (ifr->ifr_netem[0] < 0 || ifr->ifr_netem[0] > 100 || ifr->ifr_netem[1] < 0 ||
            ifr->ifr_netem[1] > 100)
            return -EINVAL;
        ifp->netem_loss = ifr->ifr_netem[0];
        ifp->netem_delay = ifr->ifr_netem[1];
        return 0;
    default:
        return -ENOTTY;
    }
}

int netif_ioctl(unsigned long request, unsigned long arg)
{
    struct netif *ifp;
    struct ifreq ifr;
    uint32_t flags;
    int err;

    if (is_setting(request) && !is_root())
        return -EPERM;
    if (request == SIOCADDRT || request == SIOCDELRT)
        return route_ioctl(request, arg);
    if (request == SIOCGIFCONF)
        return ifconf(arg);
    if ((request < SIOCGIFNAME || request > SIOCGIFINDEX) && request != SIOCSIFNETEM && request != SIOCGIFNETEM)
        return -ENOTTY;
    if (copy_from_user(&ifr, (void *) arg, sizeof(ifr)))
        return -EFAULT;
    ifr.ifr_name[IFNAMSIZ - 1] = '\0';
    ifp = request == SIOCGIFNAME ? netif_by_index(ifr.ifr_ifindex) : netif_find(ifr.ifr_name);
    if (ifp == NULL)
        return -ENODEV;
    if (request == SIOCGIFNAME) {
        memcpy(ifr.ifr_name, ifp->name, IFNAMSIZ);
        err = 0;
    } else {
        flags = net_lock();
        err = if_request(ifp, request, &ifr);
        net_unlock(flags);
    }

    return err ? err : copy_to_user((void *) arg, &ifr, sizeof(ifr));
}

void netif_show(net_print_t out, void *ctx)
{
    out(ctx, "Inter-|   Receive                                                |  Transmit\n"
             " face |bytes    packets errs drop fifo frame compressed multicast|"
             "bytes    packets errs drop fifo colls carrier compressed\n");
    for (struct netif *ifp = netif_list; ifp != NULL; ifp = ifp->next)
        out(ctx, "%6s: %7u %7u %4u %4u    0     0          0         0 %8u %7u %4u %4u    0     0       0"
                 "          0\n",
            ifp->name, ifp->rx_bytes, ifp->rx_packets, ifp->rx_errors, ifp->rx_dropped, ifp->tx_bytes,
            ifp->tx_packets, ifp->tx_errors, ifp->tx_dropped);
}
