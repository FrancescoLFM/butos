/* scanf family: one engine reading through the FILE buffer */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <inttypes.h>
#include <stddef.h>
#include <ctype.h>
#include <wchar.h>
#include <errno.h>
#include "stdio_impl.h"

enum { L_NONE, L_HH, L_H, L_L, L_LL, L_J, L_Z, L_T, L_LD };

struct in {
    FILE *f;
    size_t count;   /* characters consumed */
    int eof;
};

static int in_get(struct in *in)
{
    int c = getc_fast(in->f);
    if (c == EOF)
        in->eof = 1;
    else
        in->count++;
    return c;
}

static void in_unget(struct in *in, int c)
{
    if (c != EOF) {
        ungetc(c, in->f);
        in->count--;
    }
}

static void skip_space(struct in *in)
{
    int c;
    while ((c = in_get(in)) != EOF && isspace(c))
        ;
    in_unget(in, c);
}

static void store_int(void *p, int len, uintmax_t v)
{
    switch (len) {
    case L_HH: *(char *) p = (char) v; break;
    case L_H: *(short *) p = (short) v; break;
    case L_L: *(long *) p = (long) v; break;
    case L_LL: case L_LD: *(long long *) p = (long long) v; break;
    case L_J: *(intmax_t *) p = (intmax_t) v; break;
    case L_Z: *(size_t *) p = (size_t) v; break;
    case L_T: *(ptrdiff_t *) p = (ptrdiff_t) v; break;
    default: *(int *) p = (int) v; break;
    }
}

/* Reads an integer; returns 0 on matching failure */
static int scan_int(struct in *in, int width, int base, int is_signed, uintmax_t *res)
{
    char buf[128];
    int n = 0, c, digits = 0;
    int max = width > 0 && width < (int) sizeof buf - 1 ? width : (int) sizeof buf - 1;
    char *end;

    c = in_get(in);
    if ((c == '+' || c == '-') && n < max) {
        buf[n++] = (char) c;
        c = in_get(in);
    }
    if ((base == 0 || base == 16) && c == '0' && n < max) {
        buf[n++] = (char) c;
        digits = 1;
        c = in_get(in);
        if ((c == 'x' || c == 'X') && n < max) {
            buf[n++] = (char) c;
            c = in_get(in);
            base = 16;
            digits = 0;
        } else if (base == 0)
            base = 8;
    }
    if (base == 0)
        base = 10;
    while (n < max && c != EOF) {
        int v;
        if (isdigit(c))
            v = c - '0';
        else if (isalpha(c))
            v = tolower(c) - 'a' + 10;
        else
            break;
        if (v >= base)
            break;
        buf[n++] = (char) c;
        digits++;
        c = in_get(in);
    }
    in_unget(in, c);
    if (!digits) {
        /* "0x" with no hex digits still scans as 0 */
        if (n >= 2 && (buf[n - 1] == 'x' || buf[n - 1] == 'X') && buf[n - 2] == '0') {
            *res = 0;
            return 1;
        }
        return 0;
    }
    buf[n] = 0;
    errno = 0;
    if (is_signed)
        *res = (uintmax_t) strtoimax(buf, &end, base);
    else
        *res = strtoumax(buf, &end, base);
    return 1;
}

static int match_word(struct in *in, char *buf, int *n, int max, const char *word)
{
    int c;

    for (; *word; word++) {
        c = in_get(in);
        if (c == EOF || tolower(c) != *word || *n >= max) {
            in_unget(in, c);
            return 0;
        }
        buf[(*n)++] = (char) c;
    }
    return 1;
}

static int scan_float(struct in *in, int width, long double *res)
{
    char buf[512];
    int n = 0, c, digits = 0, hex = 0;
    int max = width > 0 && width < (int) sizeof buf - 1 ? width : (int) sizeof buf - 1;

    c = in_get(in);
    if ((c == '+' || c == '-') && n < max) {
        buf[n++] = (char) c;
        c = in_get(in);
    }
    if (c == 'i' || c == 'I') {
        in_unget(in, c);
        if (!match_word(in, buf, &n, max, "inf"))
            return 0;
        /* optional "inity" */
        c = in_get(in);
        if ((c == 'i' || c == 'I') && n < max) {
            buf[n++] = (char) c;
            match_word(in, buf, &n, max, "nity");
        } else
            in_unget(in, c);
        goto convert;
    }
    if (c == 'n' || c == 'N') {
        in_unget(in, c);
        if (!match_word(in, buf, &n, max, "nan"))
            return 0;
        c = in_get(in);
        if (c == '(' && n < max) {
            buf[n++] = (char) c;
            while ((c = in_get(in)) != EOF && (isalnum(c) || c == '_') && n < max)
                buf[n++] = (char) c;
            if (c == ')' && n < max)
                buf[n++] = (char) c;
            else
                in_unget(in, c);
        } else
            in_unget(in, c);
        goto convert;
    }
    if (c == '0' && n < max) {
        buf[n++] = (char) c;
        digits = 1;
        c = in_get(in);
        if ((c == 'x' || c == 'X') && n < max) {
            buf[n++] = (char) c;
            hex = 1;
            digits = 0;
            c = in_get(in);
        }
    }
    while (n < max && (hex ? isxdigit(c) : isdigit(c))) {
        buf[n++] = (char) c;
        digits++;
        c = in_get(in);
    }
    if (c == '.' && n < max) {
        buf[n++] = (char) c;
        c = in_get(in);
        while (n < max && (hex ? isxdigit(c) : isdigit(c))) {
            buf[n++] = (char) c;
            digits++;
            c = in_get(in);
        }
    }
    if (!digits) {
        in_unget(in, c);
        return 0;
    }
    if (n < max && (hex ? (c == 'p' || c == 'P') : (c == 'e' || c == 'E'))) {
        int save = n;
        buf[n++] = (char) c;
        c = in_get(in);
        if ((c == '+' || c == '-') && n < max) {
            buf[n++] = (char) c;
            c = in_get(in);
        }
        if (!isdigit(c))
            n = save;   /* the exponent marker is not part of the number */
        while (n < max && isdigit(c)) {
            buf[n++] = (char) c;
            c = in_get(in);
        }
    }
    in_unget(in, c);
convert:
    buf[n] = 0;
    *res = strtold(buf, NULL);
    return 1;
}

/* Parses a %[ set; returns the pointer after ']' or NULL */
static const char *parse_set(const char *p, unsigned char set[256])
{
    int neg = 0, i;

    memset(set, 0, 256);
    if (*p == '^') {
        neg = 1;
        p++;
    }
    if (*p == ']') {
        set[']'] = 1;
        p++;
    }
    for (; *p && *p != ']'; p++) {
        if (p[1] == '-' && p[2] && p[2] != ']') {
            for (i = (unsigned char) p[0]; i <= (unsigned char) p[2]; i++)
                set[i] = 1;
            p += 2;
        } else
            set[(unsigned char) *p] = 1;
    }
    if (!*p)
        return NULL;
    if (neg)
        for (i = 0; i < 256; i++)
            set[i] = !set[i];
    return p + 1;
}

static void *nth_arg(va_list ap0, int n)
{
    va_list ap;
    void *p = NULL;

    va_copy(ap, ap0);
    while (n-- > 0)
        p = va_arg(ap, void *);
    va_end(ap);
    return p;
}

static int do_scanf(FILE *f, const char *fmt, va_list ap0)
{
    struct in in = { f, 0, 0 };
    int assigned = 0, matched_any = 0;
    const unsigned char *p = (const unsigned char *) fmt;
    va_list ap;

    va_copy(ap, ap0);
    while (*p) {
        int suppress = 0, width = 0, len = L_NONE, alloc = 0, c, argpos = 0;
        void *dest = NULL;
        unsigned char conv;

        if (isspace(*p)) {
            skip_space(&in);
            p++;
            continue;
        }
        if (*p != '%' || p[1] == '%') {
            if (*p == '%') {
                p++;
                skip_space(&in);
            }
            c = in_get(&in);
            if (c != *p) {
                in_unget(&in, c);
                if (c == EOF && !matched_any)
                    goto input_failure;
                break;
            }
            p++;
            continue;
        }
        p++;
        if (isdigit(*p)) {
            const unsigned char *q = p;
            int n = 0;
            while (isdigit(*q))
                n = n * 10 + (*q++ - '0');
            if (*q == '$') {
                argpos = n;
                p = q + 1;
            }
        }
        if (*p == '*') {
            suppress = 1;
            p++;
        }
        while (isdigit(*p))
            width = width * 10 + (*p++ - '0');
        if (*p == 'm') {
            alloc = 1;
            p++;
        }
        switch (*p) {
        case 'h':
            if (*++p == 'h') {
                p++;
                len = L_HH;
            } else
                len = L_H;
            break;
        case 'l':
            if (*++p == 'l') {
                p++;
                len = L_LL;
            } else
                len = L_L;
            break;
        case 'q': p++; len = L_LL; break;
        case 'j': p++; len = L_J; break;
        case 'z': p++; len = L_Z; break;
        case 't': p++; len = L_T; break;
        case 'L': p++; len = L_LD; break;
        }
        conv = *p++;
        if (!conv)
            break;
        if (!suppress && conv != '%')
            dest = argpos ? nth_arg(ap0, argpos) : va_arg(ap, void *);

        if (conv != '[' && conv != 'c' && conv != 'n' && conv != 'C')
            skip_space(&in);

        switch (conv) {
        case 'n':
            if (!suppress)
                store_int(dest, len, in.count);
            continue;
        case 'd':
        case 'i':
        case 'u':
        case 'o':
        case 'x':
        case 'X':
        case 'p': {
            uintmax_t v;
            int base = conv == 'd' || conv == 'u' ? 10 : conv == 'i' ? 0 : conv == 'o' ? 8 : 16;
            c = in_get(&in);
            if (c == EOF) {
                if (!matched_any)
                    goto input_failure;
                goto done;
            }
            in_unget(&in, c);
            if (!scan_int(&in, width, base, conv == 'd' || conv == 'i', &v))
                goto done;
            matched_any = 1;
            if (!suppress) {
                if (conv == 'p')
                    *(void **) dest = (void *) (uintptr_t) v;
                else
                    store_int(dest, len, v);
                assigned++;
            }
            break;
        }
        case 'a': case 'A': case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': {
            long double v;
            c = in_get(&in);
            if (c == EOF) {
                if (!matched_any)
                    goto input_failure;
                goto done;
            }
            in_unget(&in, c);
            if (!scan_float(&in, width, &v))
                goto done;
            matched_any = 1;
            if (!suppress) {
                if (len == L_L)
                    *(double *) dest = (double) v;
                else if (len == L_LD)
                    *(long double *) dest = v;
                else
                    *(float *) dest = (float) v;
                assigned++;
            }
            break;
        }
        case 'c':
        case 'C':
        case 's':
        case 'S':
        case '[': {
            unsigned char set[256];
            int wide = len == L_L || conv == 'C' || conv == 'S';
            size_t n = 0, cap = 0;
            char *s = NULL;
            wchar_t *ws = NULL;
            int limit;

            if (conv == '[') {
                p = (const unsigned char *) parse_set((const char *) p, set);
                if (!p)
                    goto done;
            } else if (conv == 's' || conv == 'S') {
                int i;
                for (i = 0; i < 256; i++)
                    set[i] = !isspace(i);
            } else {
                memset(set, 1, sizeof set);
            }
            limit = width ? width : (conv == 'c' || conv == 'C') ? 1 : -1;
            if (!suppress) {
                if (alloc) {
                    cap = limit > 0 ? (size_t) limit + 1 : 32;
                    if (wide)
                        ws = malloc(cap * sizeof(wchar_t));
                    else
                        s = malloc(cap);
                    if (!s && !ws)
                        goto done;
                } else if (wide)
                    ws = dest;
                else
                    s = dest;
            }
            while (limit < 0 || (int) n < limit) {
                c = in_get(&in);
                if (c == EOF || !set[c]) {
                    in_unget(&in, c);
                    break;
                }
                if (s || ws) {
                    if (alloc && n + 1 >= cap) {
                        void *t;
                        cap *= 2;
                        t = wide ? realloc(ws, cap * sizeof(wchar_t)) : realloc(s, cap);
                        if (!t) {
                            free(wide ? (void *) ws : (void *) s);
                            goto done;
                        }
                        if (wide)
                            ws = t;
                        else
                            s = t;
                    }
                    if (wide)
                        ws[n] = (wchar_t) c;
                    else
                        s[n] = (char) c;
                }
                n++;
            }
            if (n == 0 || ((conv == 'c' || conv == 'C') && (int) n < limit && n == 0)) {
                if (alloc)
                    free(wide ? (void *) ws : (void *) s);
                if (in.eof && !matched_any)
                    goto input_failure;
                goto done;
            }
            matched_any = 1;
            if (!suppress) {
                if (conv != 'c' && conv != 'C') {
                    if (wide)
                        ws[n] = 0;
                    else
                        s[n] = 0;
                }
                if (alloc)
                    *(void **) dest = wide ? (void *) ws : (void *) s;
                assigned++;
            }
            break;
        }
        case '%':
            c = in_get(&in);
            if (c != '%') {
                in_unget(&in, c);
                goto done;
            }
            break;
        default:
            goto done;
        }
    }
done:
    va_end(ap);
    return assigned;
input_failure:
    va_end(ap);
    return assigned ? assigned : EOF;
}

int vfscanf(FILE *restrict f, const char *restrict fmt, va_list ap)
{
    int r;

    FLOCK(f);
    r = do_scanf(f, fmt, ap);
    FUNLOCK(f);
    return r;
}

int vscanf(const char *restrict fmt, va_list ap)
{
    return vfscanf(stdin, fmt, ap);
}

int fscanf(FILE *restrict f, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfscanf(f, fmt, ap);
    va_end(ap);
    return r;
}

int scanf(const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfscanf(stdin, fmt, ap);
    va_end(ap);
    return r;
}

static size_t str_read(FILE *f, unsigned char *buf, size_t n)
{
    (void) buf;
    (void) n;
    f->flags |= F_EOF;
    return 0;
}

int vsscanf(const char *restrict s, const char *restrict fmt, va_list ap)
{
    FILE f;

    memset(&f, 0, sizeof f);
    f.flags = F_NOWR | F_SVB;
    f.fd = -1;
    f.lbf = -1;
    f.buf = (unsigned char *) s;
    f.bufsize = strlen(s);
    f.rpos = f.buf;
    f.rend = f.buf + f.bufsize;
    f.read = str_read;
    return do_scanf(&f, fmt, ap);
}

int sscanf(const char *restrict s, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsscanf(s, fmt, ap);
    va_end(ap);
    return r;
}
