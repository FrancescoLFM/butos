/* Interface names and indexes */

#include <net/if.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int request(int req, struct ifreq *ifr)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), r, e;

    if (fd < 0)
        return -1;
    r = ioctl(fd, req, ifr);
    e = errno;
    close(fd);
    errno = e;
    return r;
}

unsigned int if_nametoindex(const char *name)
{
    struct ifreq ifr;

    memset(&ifr, 0, sizeof ifr);
    strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
    return request(SIOCGIFINDEX, &ifr) < 0 ? 0 : (unsigned int) ifr.ifr_ifindex;
}

char *if_indextoname(unsigned int index, char *name)
{
    struct ifreq ifr;

    memset(&ifr, 0, sizeof ifr);
    ifr.ifr_ifindex = (int) index;
    if (request(SIOCGIFNAME, &ifr) < 0) {
        if (errno == ENODEV)
            errno = ENXIO;
        return NULL;
    }
    return strcpy(name, ifr.ifr_name);
}

void if_freenameindex(struct if_nameindex *list)
{
    if (!list)
        return;
    for (struct if_nameindex *p = list; p->if_name; p++)
        free(p->if_name);
    free(list);
}

struct if_nameindex *if_nameindex(void)
{
    struct if_nameindex *list = calloc(1, sizeof *list), *grown;
    char name[IFNAMSIZ];
    unsigned int n = 0;

    /* Indexes are consecutive from 1 */
    while (list && if_indextoname(n + 1, name)) {
        grown = realloc(list, (n + 2) * sizeof *list);
        if (!grown) {
            if_freenameindex(list);
            return NULL;
        }
        list = grown;
        memset(&list[n], 0, 2 * sizeof *list);
        list[n].if_index = n + 1;
        list[n].if_name = strdup(name);
        if (!list[n].if_name) {
            if_freenameindex(list);
            return NULL;
        }
        n++;
    }
    return list;
}
