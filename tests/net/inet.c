/* Address conversions, interfaces and routes, /proc/net, ping on the loopback */

#include "net.h"
#include <arpa/inet.h>
#include <net/if.h>

static int has(const char *path, const char *text)
{
    static char buf[8192];
    int fd = open(path, O_RDONLY);
    size_t n;

    CHECK(fd >= 0);
    n = read_all(fd, buf, sizeof(buf) - 1);
    buf[n] = '\0';
    close(fd);
    return strstr(buf, text) != NULL;
}

static void test_inet6(void)
{
    static const char *const same[] = {
        "::", "::1", "1::", "fe80::1:2", "2001:db8::1", "::ffff:1.2.3.4", "1:2:3:4:5:6:7:8", "1:0:3:4:5:6:7:8",
        "1::4:0:0:7:8", NULL
    };
    static const char *const bad[] = {
        "", ":", ":::", "1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9", "1::2::3", "12345::", "1:", ":1", "::1.2.3", "::g",
        "1:2:3:4:5:6:7::8:9", NULL
    };
    struct in6_addr a;
    char buf[INET6_ADDRSTRLEN];

    for (int i = 0; same[i] != NULL; i++) {
        CHECK_EQ(inet_pton(AF_INET6, same[i], &a), 1);
        CHECK(inet_ntop(AF_INET6, &a, buf, sizeof buf) == buf);
        CHECK(!strcmp(buf, same[i]));
    }
    for (int i = 0; bad[i] != NULL; i++)
        CHECK_EQ(inet_pton(AF_INET6, bad[i], &a), 0);
    CHECK_EQ(inet_pton(AF_INET6, "0:0:0:0:0:0:0:1", &a), 1);
    CHECK(IN6_IS_ADDR_LOOPBACK(&a) && !memcmp(&a, &in6addr_loopback, 16));
}

static void test_text(void)
{
    struct in_addr a;
    char buf[INET_ADDRSTRLEN];

    CHECK_EQ(inet_aton("10.0.2.15", &a), 1);
    CHECK_EQ(ntohl(a.s_addr), 0x0A00020F);
    CHECK_EQ(strcmp(inet_ntoa(a), "10.0.2.15"), 0);
    CHECK_EQ(inet_aton("127.1", &a), 1);
    CHECK_EQ(ntohl(a.s_addr), INADDR_LOOPBACK);
    CHECK_EQ(inet_aton("0x7f000001", &a), 1);
    CHECK_EQ(ntohl(a.s_addr), INADDR_LOOPBACK);
    CHECK_EQ(inet_aton("1.2.3.256", &a), 0);
    CHECK_EQ(inet_aton("1.2.3.4.5", &a), 0);
    CHECK_EQ(inet_aton("1.2.3.4x", &a), 0);
    CHECK_EQ(inet_aton("", &a), 0);
    CHECK(inet_addr("bad") == INADDR_NONE);
    CHECK_EQ(inet_pton(AF_INET, "255.255.255.0", &a), 1);
    CHECK_EQ(ntohl(a.s_addr), 0xFFFFFF00);
    CHECK_EQ(inet_pton(AF_INET, "127.1", &a), 0);
    CHECK_EQ(inet_pton(AF_INET, "01.2.3.4", &a), 0);
    CHECK_EQ(inet_pton(AF_INET, "1.2.3.4.", &a), 0);
    CHECK_ERR(inet_pton(AF_UNIX, "::1", &a), EAFNOSUPPORT);
    test_inet6();
    CHECK(inet_ntop(AF_INET, &a, buf, 4) == NULL && errno == ENOSPC);
}

int main(void)
{
    char name[IFNAMSIZ];
    int fd;

    test_text();
    CHECK_EQ(if_nametoindex("lo"), 1);
    CHECK(if_indextoname(1, name) != NULL);
    CHECK_EQ(strcmp(name, "lo"), 0);
    CHECK_EQ(if_nametoindex("nope0"), 0);
    CHECK_ERR(socket(AF_INET, SOCK_RAW, 0), EPROTONOSUPPORT);
    CHECK_ERR(socket(AF_INET, SOCK_DGRAM, IPPROTO_TCP), EPROTONOSUPPORT);

    CHECK_EQ(system("ping -q -c 3 -i 0.05 127.0.0.1 > /dev/null"), 0);
    CHECK_EQ(system("ping -q -c 2 -i 0.05 -s 20000 127.0.0.1 > /dev/null"), 0);
    CHECK(has("/proc/net/dev", "lo:"));

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_EQ(system("cat /proc/net/udp > /tmp/udp.txt && route > /dev/null && ifconfig lo > /tmp/lo.txt"), 0);
    CHECK(has("/tmp/lo.txt", "inet 127.0.0.1  netmask 255.0.0.0"));
    CHECK(has("/tmp/udp.txt", "Local"));
    close(fd);
    unlink("/tmp/lo.txt");
    unlink("/tmp/udp.txt");
    CHECK(system("route add default gw 9.9.9.9 2> /dev/null") != 0);
    return 0;
}
