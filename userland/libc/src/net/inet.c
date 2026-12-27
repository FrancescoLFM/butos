/* Internet address conversions */

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint16_t htons(uint16_t x)
{
    return __bswap16(x);
}

uint16_t ntohs(uint16_t x)
{
    return __bswap16(x);
}

uint32_t htonl(uint32_t x)
{
    return __bswap32(x);
}

uint32_t ntohl(uint32_t x)
{
    return __bswap32(x);
}

/* Traditional forms: a, a.b, a.b.c, a.b.c.d with decimal, octal and hex numbers */
int inet_aton(const char *s, struct in_addr *out)
{
    unsigned long part[4], v;
    int n = 0;

    for (;;) {
        char *end;

        if (!isdigit((unsigned char) *s))
            return 0;
        errno = 0;
        part[n] = strtoul(s, &end, 0);
        if (errno)
            return 0;
        n++;
        s = end;
        if (*s != '.' || n == 4)
            break;
        s++;
    }
    if (*s != '\0' && !isspace((unsigned char) *s))
        return 0;
    /* The last number fills all the bytes left */
    v = part[n - 1];
    if (n > 1 && v >> (8 * (5 - n)))
        return 0;
    for (int i = 0; i < n - 1; i++) {
        if (part[i] > 255)
            return 0;
        v |= part[i] << (24 - 8 * i);
    }
    if (out)
        out->s_addr = htonl((uint32_t) v);
    return 1;
}

in_addr_t inet_addr(const char *s)
{
    struct in_addr a;

    return inet_aton(s, &a) ? a.s_addr : htonl(INADDR_NONE);
}

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

/* RFC 5952: the longest run of two or more zero groups becomes "::" */
static void format6(const unsigned char *a, char *out)
{
    int best = -1, best_len = 1, groups = 8;
    char *p = out;

    for (int i = 0, len; i < 8; i += len ? len : 1) {
        for (len = 0; i + len < 8 && !a[2 * (i + len)] && !a[2 * (i + len) + 1]; len++)
            ;
        if (len > best_len) {
            best = i;
            best_len = len;
        }
    }
    /* ::ffff:1.2.3.4 */
    if (best == 0 && best_len == 5 && a[10] == 0xff && a[11] == 0xff)
        groups = 6;
    for (int i = 0; i < groups; i++) {
        if (i == best) {
            p += sprintf(p, "::");
            i += best_len - 1;
            continue;
        }
        if (i > 0 && i != best + best_len)
            *p++ = ':';
        p += sprintf(p, "%x", (unsigned) (a[2 * i] << 8 | a[2 * i + 1]));
    }
    if (groups == 6)
        sprintf(p, ":%d.%d.%d.%d", a[12], a[13], a[14], a[15]);
}

static int parse6(const char *s, unsigned char *out)
{
    unsigned char a[16];
    int n = 0, gap = -1;

    if (s[0] == ':' && s[1] != ':')
        return 0;
    for (;;) {
        const char *start = s;
        unsigned v = 0;
        int digits = 0;

        if (s[0] == ':' && s[1] == ':') {
            if (gap >= 0)
                return 0;
            gap = n;
            s += 2;
            if (*s == '\0')
                break;
            continue;
        }
        if (n > 0 && gap != n && *s++ != ':')
            return 0;
        start = s;
        for (; isxdigit((unsigned char) *s); s++) {
            if (++digits > 4)
                return 0;
            v = v << 4 | (unsigned) (isdigit((unsigned char) *s) ? *s - '0' : (*s | 32) - 'a' + 10);
        }
        if (*s == '.') {
            if (n > 12 || inet_pton(AF_INET, start, a + n) != 1)
                return 0;
            n += 4;
            break;
        }
        if (!digits || n >= 16)
            return 0;
        a[n++] = (unsigned char) (v >> 8);
        a[n++] = (unsigned char) v;
        if (*s == '\0')
            break;
        if (n >= 16)
            return 0;
    }
    if (gap < 0 ? n != 16 : n >= 16)
        return 0;
    memset(out, 0, 16);
    if (gap < 0)
        gap = n;
    memcpy(out, a, (size_t) gap);
    memcpy(out + 16 - (n - gap), a + gap, (size_t) (n - gap));

    return 1;
}

const char *inet_ntop(int af, const void *restrict src, char *restrict dst, socklen_t size)
{
    const unsigned char *a = src;
    char buf[INET6_ADDRSTRLEN];

    if (af == AF_INET) {
        snprintf(buf, sizeof buf, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
    } else if (af == AF_INET6) {
        format6(a, buf);
    } else {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    if (strlen(buf) >= size) {
        errno = ENOSPC;
        return NULL;
    }
    return strcpy(dst, buf);
}

/* IPv4: only a.b.c.d in decimal */
int inet_pton(int af, const char *restrict s, void *restrict dst)
{
    unsigned char a[4];

    if (af == AF_INET6)
        return parse6(s, dst);
    if (af != AF_INET) {
        errno = EAFNOSUPPORT;
        return -1;
    }
    for (int i = 0; i < 4; i++) {
        int v = 0, digits = 0;

        for (; isdigit((unsigned char) *s); s++, digits++)
            if (digits == 3 || (digits && v == 0) || (v = v * 10 + *s - '0') > 255)
                return 0;
        if (!digits || *s++ != (i < 3 ? '.' : '\0'))
            return 0;
        a[i] = (unsigned char) v;
    }
    memcpy(dst, a, 4);
    return 1;
}

char *inet_ntoa(struct in_addr in)
{
    static char buf[INET_ADDRSTRLEN];

    return (char *) inet_ntop(AF_INET, &in, buf, sizeof buf);
}
