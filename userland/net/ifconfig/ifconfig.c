/*
 * ifconfig - show and configure the network interfaces
 *
 *   ifconfig [-a] [interface]
 *   ifconfig interface [address[/bits]] [netmask mask] [broadcast address]
 *            [mtu n] [up | down] [netem loss delay]
 *
 * netem (a butos extension for testing) drops and reorders the given
 * percentages of the packets sent.
 */
#include "netutil.h"

static int fd;

static void usage(void)
{
    fprintf(stderr, "Usage: ifconfig [-a] [interface]\n"
                    "       ifconfig interface [address[/bits]] [netmask mask] [broadcast address]\n"
                    "                [mtu n] [up | down] [netem loss%% delay%%]\n");
    exit(2);
}

/* Counters of an interface from /proc/net/dev */
static void show_counters(const char *name)
{
    unsigned long rb, rp, re, rd, tb, tp, te, td;
    char line[256], *colon, *p;
    FILE *f = fopen("/proc/net/dev", "r");

    if (f == NULL)
        return;
    while (fgets(line, sizeof(line), f) != NULL) {
        colon = strchr(line, ':');
        if (colon == NULL)
            continue;
        *colon = '\0';
        p = line + strspn(line, " ");
        if (strcmp(p, name) != 0)
            continue;
        if (sscanf(colon + 1, "%lu %lu %lu %lu %*u %*u %*u %*u %lu %lu %lu %lu", &rb, &rp, &re, &rd, &tb,
                   &tp, &te, &td) == 8) {
            printf("        RX packets %lu  bytes %lu  errors %lu  dropped %lu\n", rp, rb, re, rd);
            printf("        TX packets %lu  bytes %lu  errors %lu  dropped %lu\n", tp, tb, te, td);
        }
    }
    fclose(f);
}

static void show(const char *name)
{
    static const struct { int bit; const char *name; } bits[] = {
        { IFF_UP, "UP" }, { IFF_BROADCAST, "BROADCAST" }, { IFF_LOOPBACK, "LOOPBACK" },
        { IFF_RUNNING, "RUNNING" }, { IFF_MULTICAST, "MULTICAST" },
    };
    struct ifreq ifr;
    int flags, any = 0;

    if (if_ioctl(fd, SIOCGIFFLAGS, name, &ifr) < 0)
        err(1, "%s", name);
    flags = ifr.ifr_flags;
    printf("%s: flags=%d<", name, flags);
    for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++)
        if (flags & bits[i].bit)
            printf("%s%s", any++ ? "," : "", bits[i].name);
    if_ioctl(fd, SIOCGIFMTU, name, &ifr);
    printf(">  mtu %d\n", ifr.ifr_mtu);
    if (if_ioctl(fd, SIOCGIFADDR, name, &ifr) == 0) {
        struct in_addr a = { get_in(&ifr.ifr_addr) };

        printf("        inet %s", inet_ntoa(a));
        if_ioctl(fd, SIOCGIFNETMASK, name, &ifr);
        a.s_addr = get_in(&ifr.ifr_netmask);
        printf("  netmask %s", inet_ntoa(a));
        if (flags & IFF_BROADCAST) {
            if_ioctl(fd, SIOCGIFBRDADDR, name, &ifr);
            a.s_addr = get_in(&ifr.ifr_broadaddr);
            printf("  broadcast %s", inet_ntoa(a));
        }
        printf("\n");
    }
    if (if_ioctl(fd, SIOCGIFHWADDR, name, &ifr) == 0 && ifr.ifr_hwaddr.sa_family == ARPHRD_ETHER) {
        unsigned char *m = (unsigned char *) ifr.ifr_hwaddr.sa_data;

        printf("        ether %02x:%02x:%02x:%02x:%02x:%02x\n", m[0], m[1], m[2], m[3], m[4], m[5]);
    }
    if (if_ioctl(fd, SIOCGIFNETEM, name, &ifr) == 0 && (ifr.ifr_netem[0] || ifr.ifr_netem[1]))
        printf("        netem loss %d%%  delay %d%%\n", ifr.ifr_netem[0], ifr.ifr_netem[1]);
    show_counters(name);
    printf("\n");
}

static void show_all(int all)
{
    struct if_nameindex *list = if_nameindex();
    struct ifreq ifr;

    if (list == NULL)
        err(1, NULL);
    for (struct if_nameindex *i = list; i->if_name != NULL; i++)
        if (all || (if_ioctl(fd, SIOCGIFFLAGS, i->if_name, &ifr) == 0 && (ifr.ifr_flags & IFF_UP)))
            show(i->if_name);
    if_freenameindex(list);
}

static int number(const char *s)
{
    char *end;
    long n = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || n < 0 || n > 65535)
        errx(1, "%s: invalid number", s);
    return (int) n;
}

static void set_up(const char *name, int up)
{
    struct ifreq ifr;

    if (if_ioctl(fd, SIOCGIFFLAGS, name, &ifr) < 0)
        err(1, "%s", name);
    ifr.ifr_flags = (short) (up ? ifr.ifr_flags | IFF_UP : ifr.ifr_flags & ~IFF_UP);
    if (if_ioctl(fd, SIOCSIFFLAGS, name, &ifr) < 0)
        err(1, "%s", name);
}

int main(int argc, char **argv)
{
    in_addr_t addr = 0, mask = 0, bcast = 0;
    int have_addr = 0, have_mask = 0, have_bcast = 0, up = -1;
    const char *name;
    struct ifreq ifr;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        err(1, "socket");
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "-a") == 0)) {
        show_all(argc == 2);
        return 0;
    }
    if (argv[1][0] == '-' && strcmp(argv[1], "-a") != 0)
        usage();
    argv += strcmp(argv[1], "-a") == 0 ? 2 : 1;
    name = *argv++;
    if (*argv == NULL) {
        show(name);
        return 0;
    }
    for (; *argv != NULL; argv++) {
        const char *opt = *argv;

        if (strcmp(opt, "up") == 0) {
            up = 1;
        } else if (strcmp(opt, "down") == 0) {
            up = 0;
        } else if (strcmp(opt, "netem") == 0) {
            if (argv[1] == NULL || argv[2] == NULL)
                usage();
            ifr.ifr_netem[0] = number(argv[1]);
            ifr.ifr_netem[1] = number(argv[2]);
            if (if_ioctl(fd, SIOCSIFNETEM, name, &ifr) < 0)
                err(1, "%s: netem", name);
            argv += 2;
        } else if (strcmp(opt, "netmask") == 0 || strcmp(opt, "broadcast") == 0 || strcmp(opt, "mtu") == 0) {
            if (*++argv == NULL)
                usage();
            if (opt[0] == 'n') {
                mask = parse_addr(*argv);
                have_mask = 1;
            } else if (opt[0] == 'b') {
                bcast = parse_addr(*argv);
                have_bcast = 1;
            } else {
                ifr.ifr_mtu = number(*argv);
                if (if_ioctl(fd, SIOCSIFMTU, name, &ifr) < 0)
                    err(1, "%s: mtu", name);
            }
        } else {
            addr = parse_prefix(opt, &mask);
            have_addr = 1;
            if (strchr(opt, '/') != NULL)
                have_mask = 1;
        }
    }
    if (have_addr && if_set_addr(fd, SIOCSIFADDR, name, addr) < 0)
        err(1, "%s: address", name);
    if (have_mask && if_set_addr(fd, SIOCSIFNETMASK, name, mask) < 0)
        err(1, "%s: netmask", name);
    if (have_bcast && if_set_addr(fd, SIOCSIFBRDADDR, name, bcast) < 0)
        err(1, "%s: broadcast", name);
    if (up >= 0)
        set_up(name, up);
    return 0;
}
