/* Integer conversions */

#include <stdlib.h>
#include <inttypes.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>

/*
 * Parses an unsigned magnitude in `base` (0 = auto). Returns the value
 * clamped to `max` (with *ovf set) and the sign in *neg.
 */
static unsigned long long parse(const char *s, char **end, int base, unsigned long long max,
                                int *neg, int *ovf)
{
    const unsigned char *p = (const unsigned char *) s;
    unsigned long long v = 0;
    int any = 0;

    *neg = 0;
    *ovf = 0;
    if (base < 0 || base == 1 || base > 36) {
        errno = EINVAL;
        if (end)
            *end = (char *) s;
        return 0;
    }
    while (isspace(*p))
        p++;
    if (*p == '+' || *p == '-')
        *neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] | 32) == 'x' && isxdigit(p[2])) {
        p += 2;
        base = 16;
    } else if (base == 0)
        base = p[0] == '0' ? 8 : 10;
    for (;; p++) {
        int d;
        if (isdigit(*p))
            d = *p - '0';
        else if (isalpha(*p))
            d = (*p | 32) - 'a' + 10;
        else
            break;
        if (d >= base)
            break;
        any = 1;
        if (*ovf)
            continue;
        if (v > (max - (unsigned) d) / (unsigned) base) {
            *ovf = 1;
            v = max;
        } else
            v = v * (unsigned) base + (unsigned) d;
    }
    if (end)
        *end = (char *) (any ? (const char *) p : s);
    return v;
}

unsigned long long strtoull(const char *restrict s, char **restrict end, int base)
{
    int neg, ovf;
    unsigned long long v = parse(s, end, base, ULLONG_MAX, &neg, &ovf);

    if (ovf) {
        errno = ERANGE;
        return ULLONG_MAX;
    }
    return neg ? -v : v;
}

long long strtoll(const char *restrict s, char **restrict end, int base)
{
    int neg, ovf;
    unsigned long long v = parse(s, end, base, (unsigned long long) LLONG_MAX + 1, &neg, &ovf);

    if (ovf || (!neg && v > (unsigned long long) LLONG_MAX)) {
        errno = ERANGE;
        return neg ? LLONG_MIN : LLONG_MAX;
    }
    return neg ? (long long) (0 - v) : (long long) v;
}

unsigned long strtoul(const char *restrict s, char **restrict end, int base)
{
    int neg, ovf;
    unsigned long long v = parse(s, end, base, ULONG_MAX, &neg, &ovf);

    if (ovf) {
        errno = ERANGE;
        return ULONG_MAX;
    }
    return (unsigned long) (neg ? -v : v);
}

long strtol(const char *restrict s, char **restrict end, int base)
{
    int neg, ovf;
    unsigned long long v = parse(s, end, base, (unsigned long long) LONG_MAX + 1, &neg, &ovf);

    if (ovf || (!neg && v > (unsigned long long) LONG_MAX)) {
        errno = ERANGE;
        return neg ? LONG_MIN : LONG_MAX;
    }
    return neg ? (long) (0 - v) : (long) v;
}

intmax_t strtoimax(const char *restrict s, char **restrict end, int base)
{
    return strtoll(s, end, base);
}

uintmax_t strtoumax(const char *restrict s, char **restrict end, int base)
{
    return strtoull(s, end, base);
}

int atoi(const char *s)
{
    return (int) strtol(s, NULL, 10);
}

long atol(const char *s)
{
    return strtol(s, NULL, 10);
}

long long atoll(const char *s)
{
    return strtoll(s, NULL, 10);
}

intmax_t imaxabs(intmax_t a)
{
    return a < 0 ? -a : a;
}

imaxdiv_t imaxdiv(intmax_t a, intmax_t b)
{
    imaxdiv_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}
