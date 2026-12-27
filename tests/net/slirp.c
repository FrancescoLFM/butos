/*
 * The network card, against the user mode network of QEMU (scripts/run_tests.sh):
 * DHCP, ARP and ICMP with its gateway 10.0.2.2, TCP with the echo server at
 * 10.0.2.100 port 7. No access to the real network.
 */

#include "tcp.h"

static char text[8192];

static const char *file(const char *path)
{
    int fd = open(path, O_RDONLY);
    size_t n;

    CHECK(fd >= 0);
    n = read_all(fd, text, sizeof(text) - 1);
    text[n] = '\0';
    close(fd);
    return text;
}

/* A TCP that isn't ours at the other end */
static void test_echo(void)
{
    struct sockaddr_in a = in(0x0A000264, 7);
    int fd = client(&a);
    pid_t pid = fork();

    CHECK(pid >= 0);
    if (pid == 0) {
        send_pattern(fd, 300000);
        _exit(0);
    }
    recv_pattern(fd, 300000);
    wait_ok(pid);
    close(fd);
}

int main(void)
{
    struct sockaddr_in to;
    char buf[16];
    long t;
    int s;

    CHECK(if_nametoindex("eth0") > 0);
    CHECK_EQ(system("dhcpc -1 eth0"), 0);
    CHECK_EQ(system("ifconfig eth0 > /tmp/eth0.txt && route > /tmp/route.txt"), 0);
    CHECK(strstr(file("/tmp/eth0.txt"), "inet 10.0.2.15  netmask 255.255.255.0  broadcast 10.0.2.255") != NULL);
    CHECK(strstr(file("/tmp/route.txt"), "default         10.0.2.2") != NULL);
    CHECK(strstr(file("/etc/resolv.conf"), "nameserver 10.0.2.3") != NULL);

    CHECK_EQ(system("ping -c 3 -i 0.1 10.0.2.2"), 0);
    CHECK(strstr(file("/proc/net/arp"), "10.0.2.2 ") != NULL);
    /* Fragments in both directions */
    CHECK_EQ(system("ping -q -c 2 -i 0.1 -s 4000 10.0.2.2"), 0);
    /* This host's own address goes through the loopback */
    CHECK_EQ(system("ping -q -c 1 10.0.2.15"), 0);

    test_echo();

    /* Nobody has this address: ARP gives up after three seconds */
    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = inet_addr("10.0.2.77");
    to.sin_port = htons(9);
    CHECK_EQ(connect(s, SA(&to), sizeof(to)), 0);
    t = now_ms();
    CHECK_EQ(send(s, "x", 1, 0), 1);
    CHECK_ERR(recv(s, buf, sizeof(buf), 0), EHOSTUNREACH);
    t = now_ms() - t;
    CHECK(t > 1500 && t < 8000);
    close(s);

    /* Without the interface there is no way there */
    CHECK_EQ(system("ifconfig eth0 down"), 0);
    s = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_ERR(sendto(s, "x", 1, 0, SA(&to), sizeof(to)), ENETUNREACH);
    close(s);
    return 0;
}
