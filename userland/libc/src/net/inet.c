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

const char *inet_ntop(int af, const void *restrict src, char *restrict dst, socklen_t size)
{
    const unsigned char *a = src;
    char buf[INET_ADDRSTRLEN];

    if (af != AF_INET) {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    snprintf(buf, sizeof buf, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
    if (strlen(buf) >= size) {
        errno = ENOSPC;
        return NULL;
    }
    return strcpy(dst, buf);
}

/* Only a.b.c.d in decimal */
int inet_pton(int af, const char *restrict s, void *restrict dst)
{
    unsigned char a[4];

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
