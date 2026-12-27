/*
 * printf family. One formatting engine (do_printf) writes to a FILE; the
 * string variants use a FILE whose write callback fills the caller's
 * buffer. Supports flags - + space # 0, width/precision (also *, and the
 * positional forms %n$ and *n$), length modifiers hh h l ll j z t L q and
 * conversions d i u o x X c s p n % m (C, S = lc, ls) and the floating point
 * conversions f F e E g G a A, printed from the exact decimal expansion.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
#include <errno.h>
#include <wchar.h>
#include <math.h>
#include <unistd.h>
#include "stdio_impl.h"
#include "../internal/libc.h"
#include "../fp/fp.h"

#define FL_LEFT     0x01
#define FL_PLUS     0x02
#define FL_SPACE    0x04
#define FL_ALT      0x08
#define FL_ZERO     0x10

enum {
    T_NONE, T_INT, T_UINT, T_LONG, T_ULONG, T_LLONG, T_ULLONG, T_SHORT, T_USHORT,
    T_CHAR, T_UCHAR, T_SIZE, T_SSIZE, T_PTRDIFF, T_IMAX, T_UMAX, T_PTR,
    T_DBL, T_LDBL, T_WINT
};

enum { L_NONE, L_HH, L_H, L_L, L_LL, L_J, L_Z, L_T, L_LD };

#define MAXPOS 64

union arg {
    uintmax_t i;
    long double f;
    void *p;
};

struct out {
    FILE *f;
    size_t count;
};

static void out(struct out *o, const char *s, size_t n)
{
    o->count += n;
    if (!(o->f->flags & F_ERR))
        __fwritex((const unsigned char *) s, n, o->f);
}

static void pad(struct out *o, char c, long n)
{
    char buf[32];

    if (n <= 0)
        return;
    memset(buf, c, sizeof buf);
    while (n > 0) {
        long k = n > (long) sizeof buf ? (long) sizeof buf : n;
        out(o, buf, (size_t) k);
        n -= k;
    }
}

/* Digits of digit string `d` (length nd) at positions [from, to), '0' outside */
static void out_digits(struct out *o, const char *d, int nd, long from, long to)
{
    char buf[64];
    int k = 0;
    long i;

    for (i = from; i < to; i++) {
        buf[k++] = (i >= 0 && i < nd) ? d[i] : '0';
        if (k == (int) sizeof buf) {
            out(o, buf, (size_t) k);
            k = 0;
        }
    }
    if (k)
        out(o, buf, (size_t) k);
}

/*
 * Rounds the exact digits d[0..nd) (value 0.d * 10^*dexp) to `keep`
 * significant digits, ties to even. The result goes in r (keep digits,
 * at least 1 char), *dexp is incremented on carry. Returns the length.
 */
static int round_digits(const char *d, int nd, long keep, char *r, int *dexp)
{
    int up = 0, i;
    long k;

    if (keep >= nd) {
        memcpy(r, d, (size_t) nd);
        return nd;
    }
    if (keep < 0) {
        r[0] = '0';
        return 0;
    }
    if (d[keep] > '5')
        up = 1;
    else if (d[keep] == '5') {
        for (i = (int) keep + 1; i < nd; i++)
            if (d[i] != '0')
                break;
        if (i < nd)
            up = 1;
        else
            up = keep > 0 && ((d[keep - 1] - '0') & 1);
    }
    memcpy(r, d, (size_t) keep);
    if (up) {
        for (k = keep - 1; k >= 0; k--) {
            if (r[k] == '9')
                r[k] = '0';
            else {
                r[k]++;
                break;
            }
        }
        if (k < 0) {
            /* all nines: 0.999 -> 0.1 * 10^(dexp+1) */
            memmove(r + 1, r, (size_t) keep);
            r[0] = '1';
            (*dexp)++;
            return keep ? (int) keep : 1;
        }
    }
    return (int) keep;
}

static void fmt_fp(struct out *o, long double y, int flags, long width, long prec, char conv)
{
    struct __fpparts p;
    char prefix[4];
    int pl = 0, upper = conv >= 'A' && conv <= 'Z';
    char lc = (char) (conv | 32);
    char small[400], rsmall[400];
    char *d = NULL, *r = NULL;
    int nd, dexp, rn, zero;
    long len, x;

    __fp_decompose_ld(y, &p);
    if (p.neg)
        prefix[pl++] = '-';
    else if (flags & FL_PLUS)
        prefix[pl++] = '+';
    else if (flags & FL_SPACE)
        prefix[pl++] = ' ';

    if (p.cls == FP_NAN || p.cls == FP_INFINITE) {
        const char *s = p.cls == FP_NAN ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        if (!(flags & FL_LEFT))
            pad(o, ' ', width - pl - 3);
        out(o, prefix, (size_t) pl);
        out(o, s, 3);
        if (flags & FL_LEFT)
            pad(o, ' ', width - pl - 3);
        return;
    }

    if (lc == 'a') {
        unsigned long long m = p.mant, frac;
        int e = p.exp, fb, ndig, i, lead;
        char hex[24], ebuf[16];
        const char *xd = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        int el;

        prefix[pl++] = '0';
        prefix[pl++] = upper ? 'X' : 'x';
        if (p.cls == FP_ZERO) {
            lead = 0;
            frac = 0;
            e = 0;
            fb = 0;
        } else {
            while (!(m >> 63)) {
                m <<= 1;
                e--;
            }
            e += 63;
            lead = 1;
            frac = m << 1;          /* 63 fraction bits, left aligned in 64 */
            fb = 64;
        }
        ndig = 16;
        for (i = 0; i < ndig; i++)
            hex[i] = xd[(frac >> (60 - 4 * i)) & 15];
        if (prec < 0) {
            for (ndig = 16; ndig > 0 && hex[ndig - 1] == '0'; ndig--)
                ;
            if (!fb)
                ndig = 0;
        } else if (prec < 16) {
            /* round to prec hex digits, ties to even */
            unsigned long long keepmask = prec ? ~0ULL << (64 - 4 * prec) : 0;
            unsigned long long rest = frac & ~keepmask;
            unsigned long long half = 1ULL << (63 - 4 * prec);
            unsigned long long kept = frac & keepmask;
            unsigned long long unit = prec ? 1ULL << (64 - 4 * prec) : 0;
            int last_odd = prec ? (int) ((kept >> (64 - 4 * prec)) & 1) : lead & 1;
            if (rest > half || (rest == half && last_odd)) {
                if (!prec)
                    lead++;
                else {
                    kept += unit;
                    if (!kept)
                        lead++;
                }
            }
            frac = kept;
            for (i = 0; i < 16; i++)
                hex[i] = xd[(frac >> (60 - 4 * i)) & 15];
            ndig = (int) prec;
        } else {
            ndig = (int) prec;
        }
        {
            int ee = e < 0 ? -e : e, k = 0;
            char tmp[12];
            do
                tmp[k++] = (char) ('0' + ee % 10);
            while ((ee /= 10));
            el = 0;
            ebuf[el++] = upper ? 'P' : 'p';
            ebuf[el++] = e < 0 ? '-' : '+';
            while (k)
                ebuf[el++] = tmp[--k];
        }
        {
            char lch = xd[lead];
            int dot = ndig > 0 || (flags & FL_ALT);
            len = pl + 1 + dot + ndig + el;
            if (!(flags & (FL_LEFT | FL_ZERO)))
                pad(o, ' ', width - len);
            out(o, prefix, (size_t) pl);
            if ((flags & FL_ZERO) && !(flags & FL_LEFT))
                pad(o, '0', width - len);
            out(o, &lch, 1);
            if (dot)
                out(o, ".", 1);
            out_digits(o, hex, 16, 0, ndig);
            out(o, ebuf, (size_t) el);
            if (flags & FL_LEFT)
                pad(o, ' ', width - len);
        }
        return;
    }

    if (prec < 0)
        prec = 6;
    zero = p.cls == FP_ZERO;
    nd = __fp_digits(zero ? 0 : p.mant, p.exp, &d, &dexp, small, (int) sizeof small);
    if (nd < 0) {
        o->f->flags |= F_ERR;
        return;
    }
    if (zero)
        dexp = 1;

    if (lc == 'g') {
        long P = prec ? prec : 1;
        int t = dexp;
        /* exponent X after rounding to P significant digits */
        if (!zero) {
            if (P < nd) {
                /* only the carry matters: check if rounding makes it 10^dexp */
                long k;
                int allnine = 1;
                for (k = 0; k < P; k++)
                    if (d[k] != '9') {
                        allnine = 0;
                        break;
                    }
                if (allnine) {
                    int up = 0, i;
                    if (d[P] > '5')
                        up = 1;
                    else if (d[P] == '5') {
                        for (i = (int) P + 1; i < nd && d[i] == '0'; i++)
                            ;
                        up = i < nd || ((d[P - 1] - '0') & 1);
                    }
                    if (up)
                        t++;
                }
            }
        }
        x = zero ? 0 : t - 1;
        if (P > x && x >= -4) {
            lc = 'f';
            prec = P - 1 - x;
        } else {
            lc = 'e';
            prec = P - 1;
        }
        if (!(flags & FL_ALT)) {
            /* trailing zeros are dropped: compute how many digits are really needed */
            long sig = lc == 'f' ? dexp + prec : prec + 1;
            if (sig > nd)
                sig = nd;
            /* after rounding the significant digits can only shrink */
            if (lc == 'f') {
                long need = sig - dexp;
                if (need < 0)
                    need = 0;
                if (need < prec)
                    prec = need;
            } else if (sig - 1 < prec) {
                prec = sig - 1 < 0 ? 0 : sig - 1;
            }
            /* rounding may create more trailing zeros: handled below */
            flags |= 0x100;     /* strip trailing zeros after rounding */
        }
    }

    {
        long keep = lc == 'f' ? dexp + prec : prec + 1;
        size_t rcap = (size_t) (keep > nd ? nd : (keep > 0 ? keep : 0)) + 2;
        r = rcap <= sizeof rsmall ? rsmall : malloc(rcap);
        if (!r) {
            if (d != small)
                free(d);
            o->f->flags |= F_ERR;
            return;
        }
        if (zero) {
            r[0] = '0';
            rn = 1;
        } else {
            rn = round_digits(d, nd, keep, r, &dexp);
            if (keep < 0 || rn == 0) {
                rn = 0;
            }
        }
    }

    if (flags & 0x100) {
        /* %g without '#': remove trailing zeros of the fraction */
        while (rn > 0 && r[rn - 1] == '0')
            rn--;
        if (lc == 'f') {
            long fd = rn - dexp;
            if (fd < 0)
                fd = 0;
            if (fd < prec)
                prec = fd;
        } else {
            long fd = rn - 1;
            if (fd < 0)
                fd = 0;
            if (fd < prec)
                prec = fd;
        }
    }

    if (lc == 'f') {
        long ilen = dexp > 0 ? dexp : 1;
        int dot = prec > 0 || (flags & FL_ALT);
        if (zero || rn == 0)
            dexp = zero ? 1 : dexp;
        len = pl + ilen + dot + prec;
        if (!(flags & (FL_LEFT | FL_ZERO)))
            pad(o, ' ', width - len);
        out(o, prefix, (size_t) pl);
        if ((flags & FL_ZERO) && !(flags & FL_LEFT))
            pad(o, '0', width - len);
        if (zero) {
            out(o, "0", 1);
            if (dot)
                out(o, ".", 1);
            pad(o, '0', prec);
        } else {
            if (dexp > 0)
                out_digits(o, r, rn, 0, dexp);
            else
                out(o, "0", 1);
            if (dot)
                out(o, ".", 1);
            out_digits(o, r, rn, dexp, dexp + prec);
        }
        if (flags & FL_LEFT)
            pad(o, ' ', width - len);
    } else {
        char ebuf[16];
        int el = 0, k = 0, dot = prec > 0 || (flags & FL_ALT);
        long ex = zero ? 0 : dexp - 1, ee;
        char tmp[12];

        ebuf[el++] = upper ? 'E' : 'e';
        ebuf[el++] = ex < 0 ? '-' : '+';
        ee = ex < 0 ? -ex : ex;
        do
            tmp[k++] = (char) ('0' + ee % 10);
        while ((ee /= 10));
        if (k < 2)
            tmp[k++] = '0';
        while (k)
            ebuf[el++] = tmp[--k];
        len = pl + 1 + dot + prec + el;
        if (!(flags & (FL_LEFT | FL_ZERO)))
            pad(o, ' ', width - len);
        out(o, prefix, (size_t) pl);
        if ((flags & FL_ZERO) && !(flags & FL_LEFT))
            pad(o, '0', width - len);
        out_digits(o, r, zero ? 1 : rn, 0, 1);
        if (dot)
            out(o, ".", 1);
        out_digits(o, r, zero ? 1 : rn, 1, 1 + prec);
        out(o, ebuf, (size_t) el);
        if (flags & FL_LEFT)
            pad(o, ' ', width - len);
    }
    if (r != rsmall)
        free(r);
    if (d != small)
        free(d);
}

static void fmt_int(struct out *o, uintmax_t v, int neg, int flags, long width, long prec, char conv)
{
    char buf[72], prefix[4];
    int n = 0, pl = 0, base = 10;
    const char *digits = "0123456789abcdef";
    long zeros, len;

    if (conv == 'X')
        digits = "0123456789ABCDEF";
    if (conv == 'o')
        base = 8;
    else if (conv == 'x' || conv == 'X' || conv == 'p')
        base = 16;
    if (conv == 'd' || conv == 'i') {
        if (neg)
            prefix[pl++] = '-';
        else if (flags & FL_PLUS)
            prefix[pl++] = '+';
        else if (flags & FL_SPACE)
            prefix[pl++] = ' ';
    }
    if (conv == 'p' || ((flags & FL_ALT) && (conv == 'x' || conv == 'X') && v)) {
        prefix[pl++] = '0';
        prefix[pl++] = conv == 'X' ? 'X' : 'x';
    }
    while (v) {
        buf[sizeof buf - 1 - n++] = digits[v % (unsigned) base];
        v /= (unsigned) base;
    }
    if (prec < 0)
        prec = 1;
    else
        flags &= ~FL_ZERO;
    if (conv == 'o' && (flags & FL_ALT) && (n == 0 || buf[sizeof buf - n] != '0') && prec <= n)
        prec = n + 1;
    zeros = prec > n ? prec - n : 0;
    len = pl + zeros + n;
    if ((flags & FL_ZERO) && !(flags & FL_LEFT) && width > len) {
        zeros += width - len;
        len = width;
    }
    if (!(flags & FL_LEFT))
        pad(o, ' ', width - len);
    out(o, prefix, (size_t) pl);
    pad(o, '0', zeros);
    out(o, buf + sizeof buf - n, (size_t) n);
    if (flags & FL_LEFT)
        pad(o, ' ', width - len);
}

static void fmt_str(struct out *o, const char *s, size_t n, int flags, long width)
{
    if (!(flags & FL_LEFT))
        pad(o, ' ', width - (long) n);
    out(o, s, n);
    if (flags & FL_LEFT)
        pad(o, ' ', width - (long) n);
}

struct spec {
    int flags;
    long width, prec;
    int wpos, ppos;     /* positional * arguments (1-based), 0 if none, -1 for plain * */
    int len;
    int apos;           /* positional argument (1-based) or 0 */
    char conv;
};

static int read_num(const char **pp)
{
    const char *p = *pp;
    long v = 0;

    while (*p >= '0' && *p <= '9') {
        if (v < INT_MAX / 10)
            v = v * 10 + (*p - '0');
        else
            v = INT_MAX;
        p++;
    }
    *pp = p;
    return (int) v;
}

/* Parses the conversion after '%'; returns 0 on a malformed spec */
static int parse_spec(const char **pp, struct spec *sp)
{
    const char *p = *pp;

    memset(sp, 0, sizeof *sp);
    sp->width = 0;
    sp->prec = -1;
    if (*p >= '1' && *p <= '9') {
        const char *q = p;
        int n = read_num(&q);
        if (*q == '$') {
            sp->apos = n;
            p = q + 1;
        }
    }
    for (;; p++) {
        if (*p == '-')
            sp->flags |= FL_LEFT;
        else if (*p == '+')
            sp->flags |= FL_PLUS;
        else if (*p == ' ')
            sp->flags |= FL_SPACE;
        else if (*p == '#')
            sp->flags |= FL_ALT;
        else if (*p == '0')
            sp->flags |= FL_ZERO;
        else if (*p == '\'')
            ;
        else
            break;
    }
    if (*p == '*') {
        p++;
        if (*p >= '1' && *p <= '9') {
            const char *q = p;
            int n = read_num(&q);
            if (*q != '$')
                return 0;
            sp->wpos = n;
            p = q + 1;
        } else
            sp->wpos = -1;
    } else
        sp->width = read_num(&p);
    if (*p == '.') {
        p++;
        if (*p == '*') {
            p++;
            if (*p >= '1' && *p <= '9') {
                const char *q = p;
                int n = read_num(&q);
                if (*q != '$')
                    return 0;
                sp->ppos = n;
                p = q + 1;
            } else
                sp->ppos = -1;
        } else {
            if (*p == '-') {
                p++;
                read_num(&p);
                sp->prec = -1;
            } else
                sp->prec = read_num(&p);
        }
    }
    switch (*p) {
    case 'h':
        if (*++p == 'h') {
            p++;
            sp->len = L_HH;
        } else
            sp->len = L_H;
        break;
    case 'l':
        if (*++p == 'l') {
            p++;
            sp->len = L_LL;
        } else
            sp->len = L_L;
        break;
    case 'q':
        p++;
        sp->len = L_LL;
        break;
    case 'j':
        p++;
        sp->len = L_J;
        break;
    case 'z':
    case 'Z':
        p++;
        sp->len = L_Z;
        break;
    case 't':
        p++;
        sp->len = L_T;
        break;
    case 'L':
        p++;
        sp->len = L_LD;
        break;
    }
    if (!*p)
        return 0;
    sp->conv = *p++;
    *pp = p;
    return 1;
}

static int arg_type(const struct spec *sp)
{
    switch (sp->conv) {
    case 'd':
    case 'i':
        switch (sp->len) {
        case L_HH: return T_CHAR;
        case L_H: return T_SHORT;
        case L_L: return T_LONG;
        case L_LL: case L_LD: return T_LLONG;
        case L_J: return T_IMAX;
        case L_Z: return T_SSIZE;
        case L_T: return T_PTRDIFF;
        default: return T_INT;
        }
    case 'u':
    case 'o':
    case 'x':
    case 'X':
        switch (sp->len) {
        case L_HH: return T_UCHAR;
        case L_H: return T_USHORT;
        case L_L: return T_ULONG;
        case L_LL: case L_LD: return T_ULLONG;
        case L_J: return T_UMAX;
        case L_Z: return T_SIZE;
        case L_T: return T_PTRDIFF;
        default: return T_UINT;
        }
    case 'c':
        return sp->len == L_L ? T_WINT : T_INT;
    case 'C':
        return T_WINT;
    case 's':
    case 'S':
    case 'p':
    case 'n':
        return T_PTR;
    case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        return sp->len == L_LD ? T_LDBL : T_DBL;
    default:
        return T_NONE;
    }
}

static void fetch(union arg *a, int type, va_list *ap)
{
    switch (type) {
    case T_INT: a->i = (uintmax_t) (intmax_t) va_arg(*ap, int); break;
    case T_UINT: a->i = va_arg(*ap, unsigned int); break;
    case T_LONG: a->i = (uintmax_t) (intmax_t) va_arg(*ap, long); break;
    case T_ULONG: a->i = va_arg(*ap, unsigned long); break;
    case T_LLONG: a->i = (uintmax_t) va_arg(*ap, long long); break;
    case T_ULLONG: a->i = va_arg(*ap, unsigned long long); break;
    case T_SHORT: a->i = (uintmax_t) (intmax_t) (short) va_arg(*ap, int); break;
    case T_USHORT: a->i = (unsigned short) va_arg(*ap, int); break;
    case T_CHAR: a->i = (uintmax_t) (intmax_t) (signed char) va_arg(*ap, int); break;
    case T_UCHAR: a->i = (unsigned char) va_arg(*ap, int); break;
    case T_SIZE: a->i = va_arg(*ap, size_t); break;
    case T_SSIZE: a->i = (uintmax_t) (intmax_t) va_arg(*ap, ptrdiff_t); break;
    case T_PTRDIFF: a->i = (uintmax_t) (intmax_t) va_arg(*ap, ptrdiff_t); break;
    case T_IMAX: a->i = (uintmax_t) va_arg(*ap, intmax_t); break;
    case T_UMAX: a->i = va_arg(*ap, uintmax_t); break;
    case T_PTR: a->p = va_arg(*ap, void *); break;
    case T_DBL: a->f = va_arg(*ap, double); break;
    case T_LDBL: a->f = va_arg(*ap, long double); break;
    case T_WINT: a->i = va_arg(*ap, wint_t); break;
    default: break;
    }
}

static int is_signed(int type)
{
    return type == T_INT || type == T_LONG || type == T_LLONG || type == T_SHORT ||
           type == T_CHAR || type == T_SSIZE || type == T_PTRDIFF || type == T_IMAX;
}

static int do_printf(FILE *f, const char *fmt, va_list ap0)
{
    struct out o = { f, 0 };
    union arg args[MAXPOS + 1];
    int types[MAXPOS + 1];
    int positional = 0, maxpos = 0;
    const char *p;
    struct spec sp;
    va_list ap;
    int saved_errno = errno;

    va_copy(ap, ap0);

    /* first pass only if there are positional arguments */
    for (p = fmt; *p; p++) {
        if (*p != '%')
            continue;
        if (p[1] == '%') {
            p++;
            continue;
        }
        {
            const char *q = p + 1;
            if (*q >= '1' && *q <= '9') {
                read_num(&q);
                if (*q == '$')
                    positional = 1;
            }
        }
        break;
    }
    if (positional) {
        int i;
        memset(types, 0, sizeof types);
        for (p = fmt; *p; ) {
            if (*p++ != '%')
                continue;
            if (*p == '%') {
                p++;
                continue;
            }
            if (!parse_spec(&p, &sp) || !sp.apos || sp.apos > MAXPOS) {
                if (sp.conv == 'm' && sp.apos == 0)
                    continue;
                va_end(ap);
                errno = EINVAL;
                return -1;
            }
            if (sp.wpos > 0 && sp.wpos <= MAXPOS) {
                types[sp.wpos] = T_INT;
                if (sp.wpos > maxpos)
                    maxpos = sp.wpos;
            }
            if (sp.ppos > 0 && sp.ppos <= MAXPOS) {
                types[sp.ppos] = T_INT;
                if (sp.ppos > maxpos)
                    maxpos = sp.ppos;
            }
            types[sp.apos] = arg_type(&sp);
            if (sp.apos > maxpos)
                maxpos = sp.apos;
        }
        for (i = 1; i <= maxpos; i++) {
            if (types[i] == T_NONE) {
                va_end(ap);
                errno = EINVAL;
                return -1;
            }
            fetch(&args[i], types[i], &ap);
        }
    }

    for (p = fmt; *p; ) {
        const char *start;
        union arg a;
        int type;
        long width, prec;
        int flags;

        if (*p != '%') {
            const char *q = strchr(p, '%');
            size_t n = q ? (size_t) (q - p) : strlen(p);
            out(&o, p, n);
            p += n;
            continue;
        }
        start = p++;
        if (*p == '%') {
            out(&o, "%", 1);
            p++;
            continue;
        }
        if (!parse_spec(&p, &sp)) {
            out(&o, start, strlen(start));
            break;
        }
        flags = sp.flags;
        width = sp.width;
        prec = sp.prec;
        if (sp.wpos) {
            int w = sp.wpos > 0 ? (int) args[sp.wpos].i : va_arg(ap, int);
            if (w < 0) {
                flags |= FL_LEFT;
                w = -w;
            }
            width = w;
        }
        if (sp.ppos) {
            int pr = sp.ppos > 0 ? (int) args[sp.ppos].i : va_arg(ap, int);
            prec = pr < 0 ? -1 : pr;
        }
        if (flags & FL_LEFT)
            flags &= ~FL_ZERO;
        if (flags & FL_PLUS)
            flags &= ~FL_SPACE;
        type = arg_type(&sp);
        if (type != T_NONE) {
            if (positional)
                a = args[sp.apos];
            else
                fetch(&a, type, &ap);
        } else {
            a.i = 0;
        }

        switch (sp.conv) {
        case 'd':
        case 'i': {
            intmax_t v = (intmax_t) a.i;
            fmt_int(&o, v < 0 ? (uintmax_t) 0 - (uintmax_t) v : (uintmax_t) v, v < 0, flags, width, prec, 'd');
            break;
        }
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            uintmax_t v = a.i;
            if (is_signed(type))
                v = (uintmax_t) (intmax_t) v;
            /* truncate to the argument's width */
            switch (type) {
            case T_UCHAR: v &= 0xff; break;
            case T_USHORT: v &= 0xffff; break;
            case T_UINT: v &= UINT_MAX; break;
            case T_ULONG: v &= ULONG_MAX; break;
            case T_SIZE: v &= SIZE_MAX; break;
            case T_PTRDIFF: v &= (uintmax_t) SIZE_MAX; break;
            default: break;
            }
            fmt_int(&o, v, 0, flags & ~(FL_PLUS | FL_SPACE), width, prec, sp.conv);
            break;
        }
        case 'p':
            fmt_int(&o, (uintptr_t) a.p, 0, flags & ~(FL_PLUS | FL_SPACE), width, prec, 'p');
            break;
        case 'c':
        case 'C':
            if (type == T_WINT) {
                char mb[8];
                size_t n = wcrtomb(mb, (wchar_t) a.i, NULL);
                if (n == (size_t) -1) {
                    va_end(ap);
                    errno = EILSEQ;
                    return -1;
                }
                fmt_str(&o, mb, n, flags, width);
            } else {
                char c = (char) a.i;
                fmt_str(&o, &c, 1, flags, width);
            }
            break;
        case 's':
        case 'S':
            if (sp.len == L_L || sp.conv == 'S') {
                const wchar_t *ws = a.p ? a.p : L"(null)";
                char mb[8];
                size_t total = 0, n;
                const wchar_t *w;
                /* measure first for the padding */
                for (w = ws; *w; w++) {
                    n = wcrtomb(mb, *w, NULL);
                    if (n == (size_t) -1) {
                        va_end(ap);
                        errno = EILSEQ;
                        return -1;
                    }
                    if (prec >= 0 && total + n > (size_t) prec)
                        break;
                    total += n;
                }
                if (!(flags & FL_LEFT))
                    pad(&o, ' ', width - (long) total);
                for (w = ws, n = 0; *w; w++) {
                    size_t k = wcrtomb(mb, *w, NULL);
                    if (n + k > total)
                        break;
                    out(&o, mb, k);
                    n += k;
                }
                if (flags & FL_LEFT)
                    pad(&o, ' ', width - (long) total);
            } else {
                const char *s = a.p ? a.p : "(null)";
                size_t n = prec >= 0 ? strnlen(s, (size_t) prec) : strlen(s);
                fmt_str(&o, s, n, flags, width);
            }
            break;
        case 'm': {
            const char *s = strerror(saved_errno);
            size_t n = strlen(s);
            if (prec >= 0 && (size_t) prec < n)
                n = (size_t) prec;
            fmt_str(&o, s, n, flags, width);
            break;
        }
        case 'n':
            switch (sp.len) {
            case L_HH: *(signed char *) a.p = (signed char) o.count; break;
            case L_H: *(short *) a.p = (short) o.count; break;
            case L_L: *(long *) a.p = (long) o.count; break;
            case L_LL: *(long long *) a.p = (long long) o.count; break;
            case L_J: *(intmax_t *) a.p = (intmax_t) o.count; break;
            case L_Z: *(size_t *) a.p = o.count; break;
            case L_T: *(ptrdiff_t *) a.p = (ptrdiff_t) o.count; break;
            default: *(int *) a.p = (int) o.count; break;
            }
            break;
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
            fmt_fp(&o, a.f, flags, width, prec, sp.conv);
            break;
        default:
            /* unknown conversion: print it as is */
            out(&o, start, (size_t) (p - start));
            break;
        }
    }
    va_end(ap);
    if (f->flags & F_ERR)
        return -1;
    if (o.count > INT_MAX) {
        errno = EOVERFLOW;
        return -1;
    }
    return (int) o.count;
}

static int locked_vfprintf(FILE *restrict f, const char *restrict fmt, va_list ap)
{
    unsigned char tmp[256];
    int r, olderr = f->flags & F_ERR;

    if (!f->wend && __towrite(f))
        return -1;
    f->flags &= ~F_ERR;
    if ((f->flags & F_UNBUF) && f->write == __stdio_write) {
        /* unbuffered stream: collect the output, then write it at once */
        unsigned char *ob = f->buf, *wb = f->wbase, *wp = f->wpos, *we = f->wend;
        size_t os = f->bufsize;
        unsigned fl = f->flags;
        f->buf = tmp;
        f->bufsize = sizeof tmp;
        f->wbase = f->wpos = tmp;
        f->wend = tmp + sizeof tmp;
        f->flags &= ~F_UNBUF;
        r = do_printf(f, fmt, ap);
        __fflush_one(f);
        f->buf = ob;
        f->bufsize = os;
        f->wbase = wb;
        f->wpos = wp;
        f->wend = we;
        f->flags = (f->flags & ~F_UNBUF) | (fl & F_UNBUF);
    } else {
        r = do_printf(f, fmt, ap);
    }
    if (f->flags & F_ERR)
        r = -1;
    f->flags |= (unsigned) olderr;
    return r;
}

int vfprintf(FILE *restrict f, const char *restrict fmt, va_list ap)
{
    int r;

    FLOCK(f);
    r = locked_vfprintf(f, fmt, ap);
    FUNLOCK(f);
    return r;
}

int vprintf(const char *restrict fmt, va_list ap)
{
    return vfprintf(stdout, fmt, ap);
}

int fprintf(FILE *restrict f, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int printf(const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

/* ---- string output ---- */

struct strbuf {
    char *s;
    size_t size;    /* usable bytes, excluding the terminator */
    size_t len;
};

static size_t str_write(FILE *f, const unsigned char *s, size_t n)
{
    struct strbuf *b = f->cookie;
    size_t room = b->size > b->len ? b->size - b->len : 0;
    size_t k = n < room ? n : room;

    memcpy(b->s + b->len, s, k);
    b->len += k;
    return n;
}

static void str_file(FILE *f, struct strbuf *b)
{
    memset(f, 0, sizeof *f);
    f->flags = F_NORD | F_SVB | F_UNBUF;
    f->fd = -1;
    f->lbf = -1;
    f->write = str_write;
    f->cookie = b;
    f->wbase = f->wpos = f->wend = f->ubuf;
}

int vsnprintf(char *restrict s, size_t n, const char *restrict fmt, va_list ap)
{
    FILE f;
    struct strbuf b;
    char dummy;
    int r;

    if (n > INT_MAX) {
        n = INT_MAX;
    }
    if (!n) {
        s = &dummy;
        n = 1;
    }
    b.s = s;
    b.size = n - 1;
    b.len = 0;
    str_file(&f, &b);
    r = do_printf(&f, fmt, ap);
    s[b.len] = 0;
    return r;
}

int vsprintf(char *restrict s, const char *restrict fmt, va_list ap)
{
    return vsnprintf(s, INT_MAX, fmt, ap);
}

int snprintf(char *restrict s, size_t n, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char *restrict s, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsnprintf(s, INT_MAX, fmt, ap);
    va_end(ap);
    return r;
}

int vasprintf(char **res, const char *fmt, va_list ap)
{
    va_list ap2;
    int n;

    va_copy(ap2, ap);
    n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    *res = NULL;
    if (n < 0)
        return -1;
    *res = malloc((size_t) n + 1);
    if (!*res)
        return -1;
    return vsnprintf(*res, (size_t) n + 1, fmt, ap);
}

int asprintf(char **res, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vasprintf(res, fmt, ap);
    va_end(ap);
    return r;
}

int vdprintf(int fd, const char *restrict fmt, va_list ap)
{
    FILE f;
    unsigned char buf[UNGET + 512];
    int r;

    memset(&f, 0, sizeof f);
    f.flags = F_NORD | F_SVB;
    f.fd = fd;
    f.lbf = -1;
    f.buf = buf + UNGET;
    f.bufsize = sizeof buf - UNGET;
    f.write = __stdio_write;
    f.wbase = f.wpos = f.buf;
    f.wend = f.buf + f.bufsize;
    r = do_printf(&f, fmt, ap);
    if (__fflush_one(&f))
        return -1;
    return r;
}

int dprintf(int fd, const char *restrict fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vdprintf(fd, fmt, ap);
    va_end(ap);
    return r;
}
