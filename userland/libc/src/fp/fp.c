/*
 * Exact conversions between binary floating point and decimal strings.
 *
 * Parsing (strtod & co.) computes the correctly rounded binary value of a
 * decimal number with big integer arithmetic: value = num / den * 2^binexp
 * is divided bit by bit to get the leading bits plus a sticky remainder.
 * Printing (printf %e/%f/%g) produces the exact decimal expansion of
 * mant * 2^exp; the caller rounds it. Both work for float, double and the
 * x87 80-bit long double, and do not use floating point arithmetic.
 */

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <errno.h>
#include "fp.h"
#include "../internal/libc.h"

typedef unsigned int u32;
typedef unsigned long long u64;

/* ---- big integers: little endian 32-bit limbs ---- */

struct big {
    int n;          /* limbs in use (no leading zero limbs) */
    int cap;
    u32 *d;
};

static void big_set(struct big *b, u64 v)
{
    b->n = 0;
    while (v) {
        b->d[b->n++] = (u32) v;
        v >>= 32;
    }
}

static int big_mul_small(struct big *b, u32 m)
{
    u64 carry = 0;
    int i;

    for (i = 0; i < b->n; i++) {
        u64 t = (u64) b->d[i] * m + carry;
        b->d[i] = (u32) t;
        carry = t >> 32;
    }
    if (carry) {
        if (b->n >= b->cap)
            return -1;
        b->d[b->n++] = (u32) carry;
    }
    return 0;
}

static int big_add_small(struct big *b, u32 a)
{
    int i;
    u64 carry = a;

    for (i = 0; carry && i < b->n; i++) {
        u64 t = (u64) b->d[i] + carry;
        b->d[i] = (u32) t;
        carry = t >> 32;
    }
    if (carry) {
        if (b->n >= b->cap)
            return -1;
        b->d[b->n++] = (u32) carry;
    }
    return 0;
}

static int big_mul_pow5(struct big *b, int e)
{
    static const u32 p5[14] = {
        1, 5, 25, 125, 625, 3125, 15625, 78125, 390625, 1953125, 9765625,
        48828125, 244140625, 1220703125
    };

    while (e > 0) {
        int k = e > 13 ? 13 : e;
        if (big_mul_small(b, p5[k]) < 0)
            return -1;
        e -= k;
    }
    return 0;
}

static int big_shl(struct big *b, int s)
{
    int w = s / 32, r = s % 32, i;

    if (b->n == 0)
        return 0;
    if (b->n + w + 1 > b->cap)
        return -1;
    if (r) {
        b->d[b->n] = 0;
        for (i = b->n; i > 0; i--)
            b->d[i] = (b->d[i] << r) | (b->d[i - 1] >> (32 - r));
        b->d[0] <<= r;
        b->n++;
    }
    if (w) {
        for (i = b->n - 1; i >= 0; i--)
            b->d[i + w] = b->d[i];
        for (i = 0; i < w; i++)
            b->d[i] = 0;
        b->n += w;
    }
    while (b->n && !b->d[b->n - 1])
        b->n--;
    return 0;
}

static void big_shr1(struct big *b)
{
    int i;

    for (i = 0; i < b->n; i++) {
        b->d[i] >>= 1;
        if (i + 1 < b->n)
            b->d[i] |= b->d[i + 1] << 31;
    }
    while (b->n && !b->d[b->n - 1])
        b->n--;
}

static int big_bitlen(const struct big *b)
{
    u32 top;
    int bits;

    if (!b->n)
        return 0;
    top = b->d[b->n - 1];
    bits = (b->n - 1) * 32;
    while (top) {
        bits++;
        top >>= 1;
    }
    return bits;
}

static int big_cmp(const struct big *a, const struct big *b)
{
    int i;

    if (a->n != b->n)
        return a->n < b->n ? -1 : 1;
    for (i = a->n - 1; i >= 0; i--)
        if (a->d[i] != b->d[i])
            return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}

/* a -= b, requires a >= b */
static void big_sub(struct big *a, const struct big *b)
{
    long long borrow = 0;
    int i;

    for (i = 0; i < a->n; i++) {
        long long t = (long long) a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        borrow = t < 0;
        a->d[i] = (u32) t;
    }
    while (a->n && !a->d[a->n - 1])
        a->n--;
}

/* b /= m, returns the remainder */
static u32 big_div_small(struct big *b, u32 m)
{
    u64 rem = 0;
    int i;

    for (i = b->n - 1; i >= 0; i--) {
        u64 cur = (rem << 32) | b->d[i];
        b->d[i] = (u32) (cur / m);
        rem = cur % m;
    }
    while (b->n && !b->d[b->n - 1])
        b->n--;
    return (u32) rem;
}

/* ---- rounding num/den * 2^binexp to `bits` bits ---- */

/*
 * Stores the correctly rounded (nearest, ties to even) value as mant * 2^exp
 * with mant < 2^bits and exp >= emin. Returns 1 on overflow past emax (the
 * exponent of the highest bit of the largest finite value), 0 otherwise.
 * num and den are destroyed.
 */
static int big_round(struct big *num, struct big *den, int binexp, int bits, int emin, int emax,
                     u64 *mant, int *exp)
{
    u32 q[4] = { 0, 0, 0, 0 };
    int lb, s, k, i, nbits, d, e, sticky, round;
    u64 m;

    if (!num->n) {
        *mant = 0;
        *exp = emin;
        return 0;
    }
    /* scale so that the quotient has bits + 3 or bits + 4 bits */
    lb = big_bitlen(num) - big_bitlen(den);
    s = bits + 3 - lb;
    if (s > 0) {
        if (big_shl(num, s) < 0)
            return -1;
    } else if (s < 0) {
        if (big_shl(den, -s) < 0)
            return -1;
    }
    k = big_bitlen(num) - big_bitlen(den);
    if (k < 0)
        k = 0;
    if (big_shl(den, k) < 0)
        return -1;
    for (i = k; i >= 0; i--) {
        if (big_cmp(num, den) >= 0) {
            big_sub(num, den);
            q[i / 32] |= 1u << (i % 32);
        }
        big_shr1(den);
    }
    sticky = num->n != 0;
    nbits = 0;
    for (i = 127; i >= 0; i--)
        if (q[i / 32] & (1u << (i % 32))) {
            nbits = i + 1;
            break;
        }

    /* drop d low bits, keeping `bits`; fewer for denormals */
    d = nbits - bits;
    e = binexp - s + d;
    if (e < emin) {
        d += emin - e;
        e = emin;
    }
    m = 0;
    for (i = nbits - 1; i >= d && i >= 0; i--)
        m = (m << 1) | ((q[i / 32] >> (i % 32)) & 1);
    round = 0;
    if (d >= 1 && d - 1 < 128)
        round = (q[(d - 1) / 32] >> ((d - 1) % 32)) & 1;
    for (i = (d - 2 < 127 ? d - 2 : 127); i >= 0; i--)
        if (q[i / 32] & (1u << (i % 32)))
            sticky = 1;
    if (round && (sticky || (m & 1))) {
        m++;
        if (bits == 64 ? m == 0 : m == (1ULL << bits)) {
            m = 1ULL << (bits - 1);
            e++;
        }
    }
    *mant = m;
    *exp = e;
    if (m) {
        int top = e - 1;
        u64 t = m;
        while (t) {
            top++;
            t >>= 1;
        }
        if (top > emax)
            return 1;
    }
    return 0;
}

/* ---- parsing ---- */

#define MAXDIG  800
#define BIGCAP  560     /* 17920 bits: 5^5800 shifted by ~70 bits fits */

static int hexval(int c)
{
    if (isdigit(c))
        return c - '0';
    c |= 32;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

int __fp_parse(const char *str, char **end, int bits, int emin, int emax,
               unsigned long long *mant, int *exp, int *neg, int *cls)
{
    const unsigned char *s = (const unsigned char *) str;
    u32 numd[BIGCAP], dend[BIGCAP];
    struct big num = { 0, BIGCAP, numd }, den = { 0, BIGCAP, dend };
    int r;

    *neg = 0;
    *cls = FP_NORMAL;
    *mant = 0;
    *exp = 0;
    while (isspace(*s))
        s++;
    if (*s == '+' || *s == '-')
        *neg = *s++ == '-';

    if ((s[0] | 32) == 'i' && (s[1] | 32) == 'n' && (s[2] | 32) == 'f') {
        s += 3;
        if (!strncasecmp((const char *) s, "inity", 5))
            s += 5;
        *cls = FP_INFINITE;
        goto done;
    }
    if ((s[0] | 32) == 'n' && (s[1] | 32) == 'a' && (s[2] | 32) == 'n') {
        s += 3;
        if (*s == '(') {
            const unsigned char *p = s + 1;
            while (isalnum(*p) || *p == '_')
                p++;
            if (*p == ')')
                s = p + 1;
        }
        *cls = FP_NAN;
        goto done;
    }

    if (s[0] == '0' && (s[1] | 32) == 'x' && (hexval(s[2]) >= 0 || (s[2] == '.' && hexval(s[3]) >= 0))) {
        u64 m = 0;
        int e2 = 0, any = 0, dot = 0, extra = 0;
        long ee = 0;

        s += 2;
        for (;; s++) {
            int v;
            if (*s == '.' && !dot) {
                dot = 1;
                continue;
            }
            if ((v = hexval(*s)) < 0)
                break;
            any = 1;
            if (m >> 60) {
                if (v)
                    extra = 1;
                if (!dot)
                    e2 += 4;
            } else {
                m = (m << 4) | (u64) v;
                if (dot)
                    e2 -= 4;
            }
        }
        (void) any;
        if ((*s | 32) == 'p') {
            const unsigned char *p = s + 1;
            int eneg = 0;
            if (*p == '+' || *p == '-')
                eneg = *p++ == '-';
            if (isdigit(*p)) {
                while (isdigit(*p)) {
                    if (ee < 100000)
                        ee = ee * 10 + (*p - '0');
                    p++;
                }
                if (eneg)
                    ee = -ee;
                s = p;
            }
        }
        if (!m) {
            *cls = FP_ZERO;
            goto done;
        }
        if (ee + e2 > 40000 || ee + e2 < -40000) {
            *cls = ee + e2 > 0 ? FP_INFINITE : FP_ZERO;
            goto done;
        }
        big_set(&num, m);
        e2 += (int) ee;
        if (extra) {
            big_shl(&num, 1);
            big_add_small(&num, 1);
            e2--;
        }
        big_set(&den, 1);
        r = big_round(&num, &den, e2, bits, emin, emax, mant, exp);
        goto rounded;
    }

    {
        char digits[MAXDIG + 2];
        int nd = 0, dot = 0, any = 0, trunc = 0;
        long dexp = 0, ee = 0;
        int i;

        for (;; s++) {
            if (*s == '.' && !dot) {
                dot = 1;
                continue;
            }
            if (!isdigit(*s))
                break;
            any = 1;
            if (*s == '0' && nd == 0) {
                if (dot)
                    dexp--;
                continue;
            }
            if (nd < MAXDIG) {
                digits[nd++] = (char) (*s - '0');
                if (dot)
                    dexp--;
            } else {
                if (*s != '0')
                    trunc = 1;
                if (!dot)
                    dexp++;
            }
        }
        if (!any) {
            if (end)
                *end = (char *) str;
            return 0;
        }
        if ((*s | 32) == 'e') {
            const unsigned char *p = s + 1;
            int eneg = 0;
            if (*p == '+' || *p == '-')
                eneg = *p++ == '-';
            if (isdigit(*p)) {
                while (isdigit(*p)) {
                    if (ee < 1000000)
                        ee = ee * 10 + (*p - '0');
                    p++;
                }
                if (eneg)
                    ee = -ee;
                s = p;
            }
        }
        if (!nd) {
            *cls = FP_ZERO;
            goto done;
        }
        while (nd > 1 && digits[nd - 1] == 0) {
            nd--;
            dexp++;
        }
        if (trunc) {
            digits[nd++] = 1;   /* strictly between the kept digits and the next value */
            dexp--;
        }
        dexp += ee;
        /* quick range checks: value < 10^(nd + dexp) */
        if (nd + dexp - 1 > (long) ((emax + 1) * 0.30103) + 1) {
            *cls = FP_INFINITE;
            errno = ERANGE;
            goto done;
        }
        if (nd + dexp < (long) (emin * 0.30103) - 2) {
            *cls = FP_ZERO;
            errno = ERANGE;
            goto done;
        }
        big_set(&num, 0);
        for (i = 0; i < nd; ) {
            u32 chunk = 0, mul = 1;
            int k;
            for (k = 0; k < 9 && i < nd; k++, i++) {
                chunk = chunk * 10 + (u32) digits[i];
                mul *= 10;
            }
            big_mul_small(&num, mul);
            if (!num.n)
                big_set(&num, chunk);
            else
                big_add_small(&num, chunk);
        }
        big_set(&den, 1);
        if (dexp >= 0) {
            if (big_mul_pow5(&num, (int) dexp) < 0)
                r = 1;
            else
                r = big_round(&num, &den, (int) dexp, bits, emin, emax, mant, exp);
        } else {
            if (big_mul_pow5(&den, (int) -dexp) < 0) {
                *mant = 0;
                r = 0;
            } else
                r = big_round(&num, &den, (int) dexp, bits, emin, emax, mant, exp);
        }
    }
rounded:
    if (r) {
        *cls = FP_INFINITE;
        errno = ERANGE;
    } else if (!*mant) {
        *cls = FP_ZERO;
        errno = ERANGE;
    } else {
        /* denormal results are range errors too */
        u64 m = *mant;
        int top = *exp - 1;
        while (m) {
            top++;
            m >>= 1;
        }
        *cls = FP_NORMAL;
        if (top < emin + bits - 1) {
            *cls = FP_SUBNORMAL;
            errno = ERANGE;
        }
    }
done:
    if (end)
        *end = (char *) s;
    return 1;
}

/* ---- assembling values ---- */

static void normalize(u64 *m, int *e, int bits, int emin)
{
    if (!*m)
        return;
    while (!(*m >> (bits - 1)) && *e > emin) {
        *m <<= 1;
        (*e)--;
    }
}

double __fp_compose_d(unsigned long long m, int e, int neg)
{
    union { double f; u64 i; } u;

    normalize(&m, &e, 53, -1074);
    if (!m)
        u.i = 0;
    else if (!(m >> 52))
        u.i = m;
    else if (e + 1075 >= 2047)
        u.i = 0x7ffULL << 52;
    else
        u.i = ((u64) (e + 1075) << 52) | (m & ((1ULL << 52) - 1));
    if (neg)
        u.i |= 1ULL << 63;
    return u.f;
}

float __fp_compose_f(unsigned long long m, int e, int neg)
{
    union { float f; u32 i; } u;

    normalize(&m, &e, 24, -149);
    if (!m)
        u.i = 0;
    else if (!(m >> 23))
        u.i = (u32) m;
    else if (e + 150 >= 255)
        u.i = 0xffu << 23;
    else
        u.i = ((u32) (e + 150) << 23) | (u32) (m & ((1u << 23) - 1));
    if (neg)
        u.i |= 1u << 31;
    return u.f;
}

#if LDBL_MANT_DIG == 64
union ldshape {
    long double f;
    struct {
        u64 m;
        unsigned short se;
    } i;
};

long double __fp_compose_ld(unsigned long long m, int e, int neg)
{
    union ldshape u;

    u.f = 0;
    normalize(&m, &e, 64, -16445);
    if (!m) {
        u.i.m = 0;
        u.i.se = 0;
    } else if (!(m >> 63)) {
        u.i.m = m;
        u.i.se = 0;
    } else if (e + 16446 >= 32767) {
        u.i.m = 1ULL << 63;
        u.i.se = 32767;
    } else {
        u.i.m = m;
        u.i.se = (unsigned short) (e + 16446);
    }
    if (neg)
        u.i.se |= 0x8000;
    return u.f;
}

void __fp_decompose_ld(long double x, struct __fpparts *p)
{
    union ldshape u;
    int be;

    u.f = x;
    be = u.i.se & 0x7fff;
    p->neg = u.i.se >> 15;
    p->mant = u.i.m;
    if (be == 0x7fff) {
        p->cls = (u.i.m << 1) ? FP_NAN : FP_INFINITE;
        p->exp = 0;
        return;
    }
    if (!u.i.m) {
        p->cls = FP_ZERO;
        p->exp = 0;
        return;
    }
    p->cls = be ? FP_NORMAL : FP_SUBNORMAL;
    p->exp = (be ? be : 1) - 16383 - 63;
}
#else
/* long double is double (host tests on arm64) */
long double __fp_compose_ld(unsigned long long m, int e, int neg)
{
    return __fp_compose_d(m, e, neg);
}

void __fp_decompose_ld(long double x, struct __fpparts *p)
{
    union { double f; u64 i; } u;
    int be;

    u.f = (double) x;
    be = (int) ((u.i >> 52) & 0x7ff);
    p->neg = (int) (u.i >> 63);
    p->mant = u.i & ((1ULL << 52) - 1);
    if (be == 0x7ff) {
        p->cls = p->mant ? FP_NAN : FP_INFINITE;
        p->exp = 0;
        return;
    }
    if (!be && !p->mant) {
        p->cls = FP_ZERO;
        p->exp = 0;
        return;
    }
    p->cls = be ? FP_NORMAL : FP_SUBNORMAL;
    if (be)
        p->mant |= 1ULL << 52;
    p->exp = (be ? be : 1) - 1075;
}
#endif

/* ---- printing: exact decimal digits ---- */

int __fp_digits(unsigned long long mant, int e2, char **digits, int *dexp, char *small, int smallcap)
{
    struct big b;
    u32 stackd[160], stackc[180];
    u32 *chunks, *heap = NULL;
    int limbs, nchunks = 0, nd, i, j, bitsneeded;
    char *out;

    if (!mant) {
        small[0] = '0';
        small[1] = 0;
        *digits = small;
        *dexp = 1;
        return 1;
    }
    /* mant * 2^e2 = mant * 5^-e2 / 10^-e2 for e2 < 0 */
    bitsneeded = 64 + (e2 >= 0 ? e2 : (-e2 * 7 + 2) / 3) + 64;
    limbs = bitsneeded / 32 + 2;
    b.cap = limbs;
    if (limbs <= 160) {
        b.d = stackd;
        chunks = stackc;
    } else {
        heap = malloc((size_t) limbs * sizeof(u32) * 3);
        if (!heap)
            return -1;
        b.d = heap;
        chunks = heap + limbs;
    }
    big_set(&b, mant);
    if (e2 >= 0)
        big_shl(&b, e2);
    else
        big_mul_pow5(&b, -e2);

    /* base 10^9 chunks, least significant first */
    while (b.n)
        chunks[nchunks++] = big_div_small(&b, 1000000000u);
    nd = nchunks * 9;
    out = nd + 1 <= smallcap ? small : malloc((size_t) nd + 1);
    if (!out) {
        free(heap);
        return -1;
    }
    for (i = nchunks - 1, j = 0; i >= 0; i--) {
        u32 c = chunks[i];
        int k;
        for (k = 8; k >= 0; k--) {
            out[j + k] = (char) ('0' + c % 10);
            c /= 10;
        }
        j += 9;
    }
    free(heap);
    /* strip leading and trailing zeros */
    for (i = 0; i < nd && out[i] == '0'; i++)
        ;
    if (i)
        memmove(out, out + i, (size_t) (nd - i));
    nd -= i;
    *dexp = nd + (e2 < 0 ? e2 : 0);
    while (nd > 1 && out[nd - 1] == '0')
        nd--;
    out[nd] = 0;
    *digits = out;
    return nd;
}
