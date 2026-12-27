/*
 * route - show and change the routing table
 *
 *   route [-n]
 *   route add|del [-net | -host] target[/bits] [netmask mask] [gw gateway] [[dev] interface]
 *
 * target may be "default". The routes to the networks of the interfaces
 * come from their addresses (ifconfig) and can't be deleted.
 */
#include "netutil.h"

static void usage(void)
{
    fprintf(stderr, "Usage: route [-n]\n"
                    "       route add|del [-net | -host] target[/bits] [netmask mask] [gw gateway]"
                    " [[dev] interface]\n");
    exit(2);
}

static const char *addr_text(unsigned long a, char *buf)
{
    struct in_addr in = { (in_addr_t) a };

    return strcpy(buf, inet_ntoa(in));
}

static void show(void)
{
    char line[256], dev[32], d[16], g[16], m[16];
    unsigned long dst, gw, mask;
    unsigned flags;
    FILE *f = fopen("/proc/net/route", "r");

    if (f == NULL)
        err(1, "/proc/net/route");
    printf("%-15s %-15s %-15s %-5s %s\n", "Destination", "Gateway", "Genmask", "Flags", "Iface");
    while (fgets(line, sizeof(line), f) != NULL) {
        if (sscanf(line, "%31s %lx %lx %x %*d %*d %*d %lx", dev, &dst, &gw, &flags, &mask) != 5)
            continue;           /* the heading */
        printf("%-15s %-15s %-15s %s%s%-3s %s\n", dst || mask ? addr_text(dst, d) : "default",
               gw ? addr_text(gw, g) : "*", addr_text(mask, m), flags & RTF_UP ? "U" : "",
               flags & RTF_GATEWAY ? "G" : "", flags & RTF_HOST ? "H" : "", dev);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    in_addr_t dst = 0, mask = 0xFFFFFFFFu, gw = 0;
    const char *dev = NULL, *target;
    int req, fd, host = 0;

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "-n") == 0)) {
        show();
        return 0;
    }
    if (strcmp(argv[1], "add") == 0)
        req = SIOCADDRT;
    else if (strcmp(argv[1], "del") == 0)
        req = SIOCDELRT;
    else
        usage();
    argv += 2;
    if (*argv != NULL && (strcmp(*argv, "-net") == 0 || strcmp(*argv, "-host") == 0))
        host = strcmp(*argv++, "-host") == 0;
    if (*argv == NULL)
        usage();
    target = *argv++;
    if (strcmp(target, "default") == 0)
        mask = 0;
    else
        dst = parse_prefix(target, &mask);
    for (; *argv != NULL; argv++) {
        if (strcmp(*argv, "netmask") == 0 && argv[1] != NULL && !host)
            mask = parse_addr(*++argv);
        else if (strcmp(*argv, "gw") == 0 && argv[1] != NULL)
            gw = parse_addr(*++argv);
        else if (strcmp(*argv, "dev") == 0 && argv[1] != NULL)
            dev = *++argv;
        else if (dev == NULL)
            dev = *argv;
        else
            usage();
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        err(1, "socket");
    if (route_change(fd, req, dst, mask, gw, dev) < 0)
        err(1, "%s", target);
    return 0;
}
