#include <net/inet.h>
#include <net/netif.h>
#include <proc/cred.h>
#include <libs/print.h>
#include <libs/random.h>
#include <libs/string.h>
#include <butos/errno.h>

int inet_may_bind(uint16_t port)
{
    return port == 0 || ntohs(port) >= 1024 || is_root();
}

uint16_t inet_pick_port(int (*used)(uint16_t port, uint32_t laddr), uint32_t laddr)
{
    unsigned count = PORT_EPHEMERAL_END - PORT_EPHEMERAL + 1, start = random_next() % count;

    for (unsigned i = 0; i < count; i++) {
        uint16_t port = htons(PORT_EPHEMERAL + (start + i) % count);

        if (!used(port, laddr))
            return port;
    }

    return 0;
}

int inet_setsockopt(struct socket *so, int level, int name, const void *val, size_t len)
{
    char ifname[IFNAMSIZ];
    struct netif *ifp;
    int n;

    if (level == SOL_SOCKET && name == SO_BINDTODEVICE) {
        if (!is_root())
            return -EPERM;
        memset(ifname, 0, sizeof(ifname));
        memcpy(ifname, val, MIN(len, sizeof(ifname) - 1));
        if (ifname[0] == '\0') {
            so->bound_if = 0;
            return 0;
        }
        ifp = netif_find(ifname);
        if (ifp == NULL)
            return -ENODEV;
        so->bound_if = ifp->index;
        return 0;
    }
    if (level != IPPROTO_IP || (name != IP_TTL && name != IP_TOS))
        return -ENOPROTOOPT;
    if (len < sizeof(n))
        return -EINVAL;
    memcpy(&n, val, sizeof(n));
    if (name == IP_TTL) {
        if (n == -1)
            n = IP_DEFAULT_TTL;
        if (n < 1 || n > 255)
            return -EINVAL;
        so->ttl = n;
    }

    return 0;
}

int inet_getsockopt(struct socket *so, int level, int name, void *val, size_t *len)
{
    int n = 0;

    if (level != IPPROTO_IP || (name != IP_TTL && name != IP_TOS))
        return -ENOPROTOOPT;
    if (name == IP_TTL)
        n = so->ttl;
    *len = MIN(*len, sizeof(n));
    memcpy(val, &n, *len);

    return 0;
}

char *inet_format(char *buf, uint32_t addr, uint16_t port)
{
    const uint8_t *a = (const uint8_t *) &addr;

    ksnprintf(buf, 24, "%u.%u.%u.%u:%u", a[0], a[1], a[2], a[3], ntohs(port));

    return buf;
}
