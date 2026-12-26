/*
 * ping - send ICMP echo requests
 *
 *   ping [-q] [-c count] [-i seconds] [-s size] [-t ttl] [-W seconds] host
 *
 * Exits with 0 if at least one answer came back, 1 if none, 2 on errors.
 */
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <signal.h>
#include <sys/time.h>
#include <time.h>
#include "netutil.h"

#define SIZE_MAX_DATA   (IP_MAXPACKET - 20 - 8)

static volatile sig_atomic_t stop;

static void on_int(int sig)
{
    (void) sig;
    stop = 1;
}

static void usage(void)
{
    fprintf(stderr, "Usage: ping [-q] [-c count] [-i seconds] [-s size] [-t ttl] [-W seconds] host\n");
    exit(2);
}

static double now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec * 1000 + (double) ts.tv_nsec / 1e6;
}

static uint16_t checksum(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint32_t sum = 0;

    for (; n > 1; n -= 2, p += 2)
        sum += (uint32_t) (p[0] | p[1] << 8);
    if (n)
        sum += *p;
    sum = (sum & 0xFFFF) + (sum >> 16);
    sum += sum >> 16;
    return (uint16_t) ~sum;
}

static double number(const char *s, double min, double max)
{
    char *end;
    double v = strtod(s, &end);

    if (*s == '\0' || *end != '\0' || v < min || v > max)
        errx(2, "%s: invalid number", s);
    return v;
}

int main(int argc, char **argv)
{
    static uint8_t out[IP_MAXPACKET], in[IP_MAXPACKET];
    double interval = 1000, wait = 2000, start, next, min = 1e9, max = 0, sum = 0, last = 0;
    long count = 0, sent = 0, got = 0, seq;
    int c, quiet = 0, size = 56, ttl = 0, fd;
    struct icmphdr *req = (struct icmphdr *) out;
    uint16_t id = (uint16_t) getpid();
    struct sockaddr_in to;
    struct sigaction sa;

    while ((c = getopt(argc, argv, "qc:i:s:t:W:")) != -1) {
        switch (c) {
        case 'q': quiet = 1; break;
        case 'c': count = (long) number(optarg, 1, 1e9); break;
        case 'i': interval = number(optarg, 0, 3600) * 1000; break;
        case 's': size = (int) number(optarg, 0, SIZE_MAX_DATA); break;
        case 't': ttl = (int) number(optarg, 1, 255); break;
        case 'W': wait = number(optarg, 0, 3600) * 1000; break;
        default: usage();
        }
    }
    if (optind != argc - 1)
        usage();
    set_in((struct sockaddr *) &to, resolve(argv[optind], 2));
    fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    /* That was all root was needed for (the program is set-user-ID) */
    if (setuid(getuid()) < 0)
        err(1, "setuid");
    if (fd < 0)
        err(2, "socket");
    if (ttl && setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl)) < 0)
        err(2, "ttl");
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_int;
    sigaction(SIGINT, &sa, NULL);

    printf("PING %s (%s): %d data bytes\n", argv[optind], inet_ntoa(to.sin_addr), size);
    fflush(stdout);
    for (int i = 0; i < size; i++)
        out[sizeof(*req) + i] = (uint8_t) i;
    start = next = now();
    while (!stop) {
        struct pollfd pfd = { fd, POLLIN, 0 };
        double t = now(), left;

        if (t >= next && (count == 0 || sent < count)) {
            memset(req, 0, sizeof(*req));
            req->type = ICMP_ECHO;
            req->un.echo.id = htons(id);
            req->un.echo.sequence = htons((uint16_t) sent);
            /* The sending time travels in the packet, when there is room */
            if (size >= (int) sizeof(t))
                memcpy(out + sizeof(*req), &t, sizeof(t));
            req->checksum = checksum(out, sizeof(*req) + (size_t) size);
            if (sendto(fd, out, sizeof(*req) + (size_t) size, 0, (struct sockaddr *) &to, sizeof(to)) < 0)
                warn("%s", inet_ntoa(to.sin_addr));
            sent++;
            last = t;
            next = t + interval;
        }
        left = count && sent >= count ? last + wait - t : next - t;
        if (count && sent >= count && (left <= 0 || got >= count))
            break;
        if (left < 0)
            left = 0;
        if (poll(&pfd, 1, (int) left + 1) <= 0)
            continue;
        {
            struct sockaddr_in from;
            socklen_t len = sizeof(from);
            ssize_t n = recvfrom(fd, in, sizeof(in), 0, (struct sockaddr *) &from, &len);
            struct ip *ip = (struct ip *) in;
            struct icmphdr *rep = (struct icmphdr *) (in + ip->ip_hl * 4);
            double rtt = -1;

            if (n < ip->ip_hl * 4 + (ssize_t) sizeof(*rep))
                continue;
            n -= ip->ip_hl * 4;
            if (rep->type == ICMP_DEST_UNREACH || rep->type == ICMP_TIME_EXCEEDED) {
                struct ip *orig = (struct ip *) (rep + 1);

                if (n >= 36 && orig->ip_dst.s_addr == to.sin_addr.s_addr && orig->ip_p == IPPROTO_ICMP)
                    printf("From %s: %s\n", inet_ntoa(from.sin_addr),
                           rep->type == ICMP_TIME_EXCEEDED ? "time to live exceeded" :
                                                             "destination unreachable");
                continue;
            }
            if (rep->type != ICMP_ECHOREPLY || rep->un.echo.id != htons(id))
                continue;
            seq = ntohs(rep->un.echo.sequence);
            got++;
            if (n >= (ssize_t) (sizeof(*rep) + sizeof(rtt))) {
                memcpy(&t, rep + 1, sizeof(t));
                rtt = now() - t;
                sum += rtt;
                min = rtt < min ? rtt : min;
                max = rtt > max ? rtt : max;
            }
            if (!quiet) {
                printf("%ld bytes from %s: icmp_seq=%ld ttl=%d", (long) n, inet_ntoa(from.sin_addr), seq,
                       ip->ip_ttl);
                if (rtt >= 0)
                    printf(" time=%.0f ms", rtt);
                printf("\n");
                fflush(stdout);
            }
        }
    }
    printf("\n--- %s ping statistics ---\n%ld packets transmitted, %ld received, %ld%% packet loss, time %.0f ms\n",
           inet_ntoa(to.sin_addr), sent, got, sent ? (sent - got) * 100 / sent : 0, now() - start);
    if (got && size >= (int) sizeof(double))
        printf("rtt min/avg/max = %.0f/%.0f/%.0f ms\n", min, sum / (double) got, max);
    return got ? 0 : 1;
}
