/* mem* functions */

#include <string.h>
#include <stdint.h>

void *memcpy(void *restrict dst, const void *restrict src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    if ((((uintptr_t) d | (uintptr_t) s) & (sizeof(unsigned long) - 1)) == 0) {
        unsigned long *dw = (unsigned long *) d;
        const unsigned long *sw = (const unsigned long *) s;
        for (; n >= sizeof(unsigned long); n -= sizeof(unsigned long))
            *dw++ = *sw++;
        d = (unsigned char *) dw;
        s = (const unsigned char *) sw;
    }
    while (n--)
        *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    if (d == s || n == 0)
        return dst;
    if (d < s || d >= s + n)
        return memcpy(dst, src, n);
    d += n;
    s += n;
    while (n--)
        *--d = *--s;
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;

    if (n >= 16) {
        unsigned long w = (unsigned char) c;
        w |= w << 8;
        w |= w << 16;
        if (sizeof w > 4)
            w |= (w << 16) << 16;
        while ((uintptr_t) d & (sizeof w - 1)) {
            *d++ = (unsigned char) c;
            n--;
        }
        for (; n >= sizeof w; n -= sizeof w, d += sizeof w)
            *(unsigned long *) d = w;
    }
    while (n--)
        *d++ = (unsigned char) c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;

    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = s;

    for (; n; n--, p++)
        if (*p == (unsigned char) c)
            return (void *) p;
    return NULL;
}

void *memrchr(const void *s, int c, size_t n)
{
    const unsigned char *p = (const unsigned char *) s + n;

    while (n--)
        if (*--p == (unsigned char) c)
            return (void *) p;
    return NULL;
}

void *memccpy(void *restrict dst, const void *restrict src, int c, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    for (; n; n--) {
        if ((*d++ = *s++) == (unsigned char) c)
            return d;
    }
    return NULL;
}

void *mempcpy(void *restrict dst, const void *restrict src, size_t n)
{
    return (char *) memcpy(dst, src, n) + n;
}

void *memmem(const void *hay, size_t hn, const void *needle, size_t nn)
{
    const unsigned char *h = hay, *n = needle;
    size_t i;

    if (nn == 0)
        return (void *) h;
    if (nn > hn)
        return NULL;
    for (i = 0; i + nn <= hn; i++) {
        const unsigned char *p = memchr(h + i, n[0], hn - nn + 1 - i);
        if (!p)
            return NULL;
        i = (size_t) (p - h);
        if (!memcmp(p, n, nn))
            return (void *) p;
    }
    return NULL;
}

int bcmp(const void *a, const void *b, size_t n)
{
    return memcmp(a, b, n);
}

void bcopy(const void *src, void *dst, size_t n)
{
    memmove(dst, src, n);
}

void bzero(void *s, size_t n)
{
    memset(s, 0, n);
}

void explicit_bzero(void *s, size_t n)
{
    volatile unsigned char *p = s;
    while (n--)
        *p++ = 0;
}

