/*
 * seq [-w] [-f format] [-s string] [first [incr]] last
 * Prints numbers from first (1) to last by incr (1), one per line (or
 * separated by -s). Floats are allowed; the default format uses as many
 * decimals as first and incr have. -w pads with zeros to equal width,
 * -f takes a printf floating point format (%e %f %g %a).
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

#define USAGE "seq [-w] [-f format] [-s string] [first [incr]] last"

static long double number(const char *s, int *decimals)
{
    char *end;
    long double v;
    const char *dot;

    errno = 0;
    v = strtold(s, &end);
    if (end == s || *end != '\0' || v != v)
        errx(1, "invalid floating point argument: '%s'", s);
    dot = strchr(s, '.');
    *decimals = 0;
    if (dot && !strpbrk(s, "eEpPxX"))
        *decimals = (int) strspn(dot + 1, "0123456789");
    else if (strpbrk(s, "eE") && !strpbrk(s, "xX"))
        *decimals = -1;     /* exponent: let %g decide */
    return v;
}

/* Builds a long double version of a user format: one floating conversion */
static char *convert_format(const char *f)
{
    char *out = cu_xmalloc(strlen(f) + 2), *o = out;
    int convs = 0;

    for (const char *p = f; *p; p++) {
        *o++ = *p;
        if (*p != '%')
            continue;
        if (p[1] == '%') {
            *o++ = *++p;
            continue;
        }
        p++;
        while (*p && strchr("-+ #0'", *p))
            *o++ = *p++;
        while (*p >= '0' && *p <= '9')
            *o++ = *p++;
        if (*p == '.') {
            *o++ = *p++;
            while (*p >= '0' && *p <= '9')
                *o++ = *p++;
        }
        if (*p == '\0' || !strchr("eEfFgGaA", *p))
            errx(1, "format '%s' has an invalid conversion", f);
        *o++ = 'L';
        *o++ = *p;
        convs++;
    }
    *o = '\0';
    if (convs != 1)
        errx(1, "format '%s' must have exactly one floating point conversion", f);
    return out;
}

int main(int argc, char *argv[])
{
    const char *sep = "\n", *user_fmt = NULL;
    char fmt[32], *ufmt = NULL;
    int equal_width = 0, i = 1, n, d_first = 0, d_incr = 0, d_last = 0, dec;
    long double first = 1, incr = 1, last, v;

    /* Options by hand: negative numbers are operands */
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        const char *a = argv[i];
        if ((a[1] >= '0' && a[1] <= '9') || a[1] == '.')
            break;
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "-w") == 0)
            equal_width = 1;
        else if (a[1] == 's' || a[1] == 'f') {
            const char *val = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (val == NULL)
                cu_usage(1, USAGE);
            if (a[1] == 's')
                sep = val;
            else
                user_fmt = val;
        } else {
            warnx("invalid option '%s'", a);
            cu_usage(1, USAGE);
        }
        i++;
    }
    n = argc - i;
    if (n < 1 || n > 3)
        cu_usage(1, USAGE);
    if (n == 1) {
        last = number(argv[i], &d_last);
    } else {
        first = number(argv[i], &d_first);
        if (n == 3)
            incr = number(argv[i + 1], &d_incr);
        last = number(argv[i + n - 1], &d_last);
    }
    if (incr == 0)
        errx(1, "invalid Zero increment value: '%s'", argv[i + 1]);

    if (user_fmt) {
        ufmt = convert_format(user_fmt);
    } else {
        dec = d_first > d_incr ? d_first : d_incr;
        if (d_first < 0 || d_incr < 0)
            strcpy(fmt, "%Lg");
        else if (equal_width) {
            /* Width of the widest of first and last */
            char a[64], b[64];
            int w;
            snprintf(a, sizeof a, "%.*Lf", dec, first);
            snprintf(b, sizeof b, "%.*Lf", dec, last);
            w = (int) (strlen(a) > strlen(b) ? strlen(a) : strlen(b));
            snprintf(fmt, sizeof fmt, "%%0%d.%dLf", w, dec);
        } else
            snprintf(fmt, sizeof fmt, "%%.%dLf", dec);
    }

    for (long long k = 0;; k++) {
        v = first + (long double) k * incr;
        if (incr > 0 ? v > last : v < last)
            break;
        if (k > 0)
            fputs(sep, stdout);
        printf(ufmt ? ufmt : fmt, v);
    }
    if (!(incr > 0 ? first > last : first < last))
        putchar('\n');
    return cu_finish(0);
}
