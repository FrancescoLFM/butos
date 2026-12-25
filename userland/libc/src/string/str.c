/* str* functions */

#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdint.h>
#include <unistd.h>

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p)
        p++;
    return (size_t) (p - s);
}

size_t strnlen(const char *s, size_t max)
{
    const char *p = memchr(s, 0, max);
    return p ? (size_t) (p - s) : max;
}

char *strcpy(char *restrict d, const char *restrict s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

char *stpcpy(char *restrict d, const char *restrict s)
{
    while ((*d = *s++))
        d++;
    return d;
}

char *strncpy(char *restrict d, const char *restrict s, size_t n)
{
    char *r = d;
    for (; n && *s; n--)
        *d++ = *s++;
    for (; n; n--)
        *d++ = 0;
    return r;
}

char *stpncpy(char *restrict d, const char *restrict s, size_t n)
{
    for (; n && *s; n--)
        *d++ = *s++;
    memset(d, 0, n);
    return d;
}

char *strcat(char *restrict d, const char *restrict s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char *strncat(char *restrict d, const char *restrict s, size_t n)
{
    char *r = d;
    d += strlen(d);
    for (; n && *s; n--)
        *d++ = *s++;
    *d = 0;
    return r;
}

size_t strlcpy(char *restrict d, const char *restrict s, size_t n)
{
    size_t len = strlen(s);

    if (n) {
        size_t c = len < n - 1 ? len : n - 1;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return len;
}

size_t strlcat(char *restrict d, const char *restrict s, size_t n)
{
    size_t l = strnlen(d, n);

    if (l == n)
        return l + strlen(s);
    return l + strlcpy(d + l, s, n - l);
}

int strcmp(const char *a, const char *b)
{
    for (; *a && *a == *b; a++, b++)
        ;
    return *(const unsigned char *) a - *(const unsigned char *) b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    if (!n)
        return 0;
    for (; --n && *a && *a == *b; a++, b++)
        ;
    return *(const unsigned char *) a - *(const unsigned char *) b;
}

int strcoll(const char *a, const char *b)
{
    return strcmp(a, b);
}

size_t strxfrm(char *restrict d, const char *restrict s, size_t n)
{
    size_t len = strlen(s);
    if (len < n)
        strcpy(d, s);
    return len;
}

int strcasecmp(const char *a, const char *b)
{
    int ca, cb;
    do {
        ca = tolower((unsigned char) *a++);
        cb = tolower((unsigned char) *b++);
    } while (ca && ca == cb);
    return ca - cb;
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    int ca = 0, cb = 0;
    while (n--) {
        ca = tolower((unsigned char) *a++);
        cb = tolower((unsigned char) *b++);
        if (!ca || ca != cb)
            break;
    }
    return ca - cb;
}

char *strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char) c)
            return (char *) s;
        if (!*s)
            return NULL;
    }
}

char *strchrnul(const char *s, int c)
{
    while (*s && *s != (char) c)
        s++;
    return (char *) s;
}

char *strrchr(const char *s, int c)
{
    const char *r = NULL;
    for (;; s++) {
        if (*s == (char) c)
            r = s;
        if (!*s)
            return (char *) r;
    }
}

char *index(const char *s, int c)
{
    return strchr(s, c);
}

char *rindex(const char *s, int c)
{
    return strrchr(s, c);
}

size_t strspn(const char *s, const char *accept)
{
    const char *p = s;
    for (; *p && strchr(accept, *p); p++)
        ;
    return (size_t) (p - s);
}

size_t strcspn(const char *s, const char *reject)
{
    const char *p = s;
    for (; *p && !strchr(reject, *p); p++)
        ;
    return (size_t) (p - s);
}

char *strpbrk(const char *s, const char *accept)
{
    s += strcspn(s, accept);
    return *s ? (char *) s : NULL;
}

char *strstr(const char *h, const char *n)
{
    size_t nl = strlen(n);

    if (!nl)
        return (char *) h;
    for (; (h = strchr(h, *n)); h++)
        if (!strncmp(h, n, nl))
            return (char *) h;
    return NULL;
}

char *strcasestr(const char *h, const char *n)
{
    size_t nl = strlen(n);

    for (; *h; h++)
        if (!strncasecmp(h, n, nl))
            return (char *) h;
    return nl ? NULL : (char *) h;
}

char *strtok_r(char *restrict s, const char *restrict sep, char **restrict save)
{
    char *end;

    if (!s && !(s = *save))
        return NULL;
    s += strspn(s, sep);
    if (!*s) {
        *save = NULL;
        return NULL;
    }
    end = s + strcspn(s, sep);
    if (*end)
        *end++ = 0;
    else
        end = NULL;
    *save = end;
    return s;
}

char *strtok(char *restrict s, const char *restrict sep)
{
    static char *save;
    return strtok_r(s, sep, &save);
}

char *strsep(char **sp, const char *sep)
{
    char *s = *sp, *end;

    if (!s)
        return NULL;
    end = s + strcspn(s, sep);
    if (*end)
        *end++ = 0;
    else
        end = NULL;
    *sp = end;
    return s;
}

char *strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    return d ? memcpy(d, s, n) : NULL;
}

char *strndup(const char *s, size_t n)
{
    size_t l = strnlen(s, n);
    char *d = malloc(l + 1);

    if (!d)
        return NULL;
    memcpy(d, s, l);
    d[l] = 0;
    return d;
}

int ffs(int i)
{
    int n = 1;
    unsigned u = (unsigned) i;
    if (!u)
        return 0;
    while (!(u & 1)) {
        u >>= 1;
        n++;
    }
    return n;
}

int ffsl(long i)
{
    int n = 1;
    unsigned long u = (unsigned long) i;
    if (!u)
        return 0;
    while (!(u & 1)) {
        u >>= 1;
        n++;
    }
    return n;
}

int ffsll(long long i)
{
    int n = 1;
    unsigned long long u = (unsigned long long) i;
    if (!u)
        return 0;
    while (!(u & 1)) {
        u >>= 1;
        n++;
    }
    return n;
}

void swab(const void *restrict src, void *restrict dst, ssize_t n)
{
    const unsigned char *s = src;
    unsigned char *d = dst;

    for (; n > 1; n -= 2, s += 2, d += 2) {
        d[0] = s[1];
        d[1] = s[0];
    }
}
