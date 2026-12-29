/*
 * <math.h> on the x87 FPU. The long double functions are the core: they use
 * the FPU transcendental instructions (fsin, fyl2x, f2xm1, fpatan...) with
 * 64-bit precision; the double and float versions round their results.
 * Errors are reported through errno (math_errhandling == MATH_ERRNO).
 */

#include <math.h>
#include <errno.h>
#include <float.h>
#include <stdint.h>
#include <limits.h>
#include <stddef.h>

typedef long double ld;

union ldshape {
    ld f;
    struct {
        uint64_t m;
        uint16_t se;
    } i;
};

union dshape {
    double f;
    uint64_t i;
};

union fshape {
    float f;
    uint32_t i;
};

#define LN2L    0.693147180559945309417232121458176568L
#define LOG2EL  1.442695040888963407359924681001892137L
#define LOG2_10L 3.321928094887362347870319429489390175L
#define LG2L    0.301029995663981195213738894724493027L
#define PIL     3.141592653589793238462643383279502884L
#define PI_2L   1.570796326794896619231321691639751442L

/* ---- classification ---- */

int __fpclassify(double x)
{
    union dshape u = { x };
    int e = (int) (u.i >> 52 & 0x7ff);
    if (!e)
        return u.i << 1 ? FP_SUBNORMAL : FP_ZERO;
    if (e == 0x7ff)
        return u.i << 12 ? FP_NAN : FP_INFINITE;
    return FP_NORMAL;
}

int __fpclassifyf(float x)
{
    union fshape u = { x };
    int e = (int) (u.i >> 23 & 0xff);
    if (!e)
        return u.i << 1 ? FP_SUBNORMAL : FP_ZERO;
    if (e == 0xff)
        return u.i << 9 ? FP_NAN : FP_INFINITE;
    return FP_NORMAL;
}

int __fpclassifyl(ld x)
{
    union ldshape u;
    int e;

    u.f = x;
    e = u.i.se & 0x7fff;
    if (!e)
        return u.i.m ? FP_SUBNORMAL : FP_ZERO;
    if (e == 0x7fff)
        return u.i.m << 1 ? FP_NAN : FP_INFINITE;
    return (u.i.m >> 63) ? FP_NORMAL : FP_NAN;
}

int __signbit(double x)
{
    union dshape u = { x };
    return (int) (u.i >> 63);
}

int __signbitf(float x)
{
    union fshape u = { x };
    return (int) (u.i >> 31);
}

int __signbitl(ld x)
{
    union ldshape u;
    u.f = x;
    return u.i.se >> 15;
}

int finite(double x)
{
    return isfinite(x);
}

int finitef(float x)
{
    return isfinite(x);
}

/* ---- x87 primitives ---- */

static ld x87_sqrt(ld x)
{
    __asm__ ("fsqrt" : "+t"(x));
    return x;
}

static ld x87_rndint(ld x)
{
    __asm__ ("frndint" : "+t"(x));
    return x;
}

static ld x87_f2xm1(ld x)
{
    __asm__ ("f2xm1" : "+t"(x));
    return x;
}

static ld x87_scale(ld x, ld n)
{
    __asm__ ("fscale" : "+t"(x) : "u"(n));
    return x;
}

/* y * log2(x) */
static ld x87_yl2x(ld x, ld y)
{
    ld r;
    __asm__ ("fyl2x" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* y * log2(x + 1), |x| < 1 - sqrt(2)/2 */
static ld x87_yl2xp1(ld x, ld y)
{
    ld r;
    __asm__ ("fyl2xp1" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* atan(y / x) with the quadrant of (x, y) */
static ld x87_patan(ld y, ld x)
{
    ld r;
    __asm__ ("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

static ld x87_prem(ld x, ld y)
{
    unsigned short sw;
    do
        __asm__ ("fprem; fnstsw %%ax" : "+t"(x), "=a"(sw) : "u"(y));
    while (sw & 0x400);
    return x;
}

static ld x87_prem1(ld x, ld y, int *quo)
{
    unsigned short sw;
    do
        __asm__ ("fprem1; fnstsw %%ax" : "+t"(x), "=a"(sw) : "u"(y));
    while (sw & 0x400);
    if (quo)
        *quo = ((sw >> 14) & 1) | ((sw >> 7) & 2) | ((sw << 1) & 4);   /* C1 C3 C0 = Q0 Q1 Q2 */
    return x;
}

/* reduces huge arguments of the trigonometric instructions */
static ld trig_arg(ld x)
{
    if (fabsl(x) >= 0x1p62L)
        x = x87_prem1(x, 2 * PIL, NULL);
    return x;
}

/* ---- basic operations ---- */

ld fabsl(ld x)
{
    union ldshape u;
    u.f = x;
    u.i.se &= 0x7fff;
    return u.f;
}

double fabs(double x)
{
    union dshape u = { x };
    u.i &= ~(1ULL << 63);
    return u.f;
}

float fabsf(float x)
{
    union fshape u = { x };
    u.i &= 0x7fffffffu;
    return u.f;
}

ld copysignl(ld x, ld y)
{
    union ldshape ux, uy;
    ux.f = x;
    uy.f = y;
    ux.i.se = (uint16_t) ((ux.i.se & 0x7fff) | (uy.i.se & 0x8000));
    return ux.f;
}

double copysign(double x, double y)
{
    union dshape ux = { x }, uy = { y };
    ux.i = (ux.i & ~(1ULL << 63)) | (uy.i & (1ULL << 63));
    return ux.f;
}

float copysignf(float x, float y)
{
    union fshape ux = { x }, uy = { y };
    ux.i = (ux.i & 0x7fffffffu) | (uy.i & 0x80000000u);
    return ux.f;
}

ld sqrtl(ld x)
{
    if (x < 0) {
        errno = EDOM;
        return NAN;
    }
    return x87_sqrt(x);
}

double sqrt(double x)
{
    return (double) sqrtl(x);
}

float sqrtf(float x)
{
    return (float) sqrtl(x);
}

/* ---- rounding ---- */

ld truncl(ld x)
{
    ld t;
    if (!isfinite(x) || fabsl(x) >= 0x1p63L)
        return x;
    t = (ld) (long long) x;
    return copysignl(t, x);
}

double trunc(double x)
{
    double t;
    if (!isfinite(x) || fabs(x) >= 0x1p52)
        return x;
    t = (double) (long long) x;
    return copysign(t, x);
}

float truncf(float x)
{
    float t;
    if (!isfinite(x) || fabsf(x) >= 0x1p23f)
        return x;
    t = (float) (long) x;
    return copysignf(t, x);
}

ld floorl(ld x)
{
    ld t = truncl(x);
    return t > x ? t - 1 : t;
}

double floor(double x)
{
    double t = trunc(x);
    return t > x ? t - 1 : t;
}

float floorf(float x)
{
    float t = truncf(x);
    return t > x ? t - 1 : t;
}

ld ceill(ld x)
{
    ld t = truncl(x);
    t = t < x ? t + 1 : t;
    return copysignl(t, x);
}

double ceil(double x)
{
    double t = trunc(x);
    t = t < x ? t + 1 : t;
    return copysign(t, x);
}

float ceilf(float x)
{
    float t = truncf(x);
    t = t < x ? t + 1 : t;
    return copysignf(t, x);
}

ld roundl(ld x)
{
    ld t = truncl(x);
    if (fabsl(x - t) >= 0.5L)
        t += x < 0 ? -1 : 1;
    return copysignl(t, x);
}

double round(double x)
{
    double t = trunc(x);
    if (fabs(x - t) >= 0.5)
        t += x < 0 ? -1 : 1;
    return copysign(t, x);
}

float roundf(float x)
{
    float t = truncf(x);
    if (fabsf(x - t) >= 0.5f)
        t += x < 0 ? -1 : 1;
    return copysignf(t, x);
}

ld rintl(ld x)
{
    return isfinite(x) ? x87_rndint(x) : x;
}

double rint(double x)
{
    return (double) rintl(x);
}

float rintf(float x)
{
    return (float) rintl(x);
}

ld nearbyintl(ld x) { return rintl(x); }
double nearbyint(double x) { return rint(x); }
float nearbyintf(float x) { return rintf(x); }

long long llrintl(ld x)
{
    long long r;
    __asm__ ("fistpll %0" : "=m"(r) : "t"(x) : "st");
    return r;
}

long long llrint(double x) { return llrintl(x); }
long long llrintf(float x) { return llrintl(x); }
long lrintl(ld x) { return (long) llrintl(x); }
long lrint(double x) { return (long) llrintl(x); }
long lrintf(float x) { return (long) llrintl(x); }
long long llroundl(ld x) { return (long long) roundl(x); }
long long llround(double x) { return (long long) roundl(x); }
long long llroundf(float x) { return (long long) roundl(x); }
long lroundl(ld x) { return (long) roundl(x); }
long lround(double x) { return (long) roundl(x); }
long lroundf(float x) { return (long) roundl(x); }

ld modfl(ld x, ld *ip)
{
    ld t = truncl(x);
    *ip = t;
    if (isinf(x))
        return copysignl(0, x);
    return copysignl(x - t, x);
}

double modf(double x, double *ip)
{
    double t = trunc(x);
    *ip = t;
    if (isinf(x))
        return copysign(0, x);
    return copysign(x - t, x);
}

float modff(float x, float *ip)
{
    float t = truncf(x);
    *ip = t;
    if (isinf(x))
        return copysignf(0, x);
    return copysignf(x - t, x);
}

ld fmodl(ld x, ld y)
{
    if (isnan(x) || isnan(y))
        return x + y;
    if (isinf(x) || y == 0) {
        errno = EDOM;
        return NAN;
    }
    if (isinf(y))
        return x;
    return x87_prem(x, y);
}

double fmod(double x, double y) { return (double) fmodl(x, y); }
float fmodf(float x, float y) { return (float) fmodl(x, y); }

ld remainderl(ld x, ld y)
{
    if (isnan(x) || isnan(y))
        return x + y;
    if (isinf(x) || y == 0) {
        errno = EDOM;
        return NAN;
    }
    if (isinf(y))
        return x;
    return x87_prem1(x, y, NULL);
}

double remainder(double x, double y) { return (double) remainderl(x, y); }
float remainderf(float x, float y) { return (float) remainderl(x, y); }
double drem(double x, double y) { return remainder(x, y); }

ld remquol(ld x, ld y, int *quo)
{
    int q = 0;
    ld r;

    if (isnan(x) || isnan(y) || isinf(x) || y == 0) {
        *quo = 0;
        return remainderl(x, y);
    }
    r = x87_prem1(x, y, &q);
    *quo = (signbit(x) != signbit(y)) ? -q : q;
    return r;
}

double remquo(double x, double y, int *q) { return (double) remquol(x, y, q); }
float remquof(float x, float y, int *q) { return (float) remquol(x, y, q); }

ld fdiml(ld x, ld y) { return isnan(x) || isnan(y) ? x + y : x > y ? x - y : 0; }
double fdim(double x, double y) { return isnan(x) || isnan(y) ? x + y : x > y ? x - y : 0; }
float fdimf(float x, float y) { return isnan(x) || isnan(y) ? x + y : x > y ? x - y : 0; }
ld fmaxl(ld x, ld y) { return isnan(x) ? y : isnan(y) ? x : x > y ? x : y; }
double fmax(double x, double y) { return isnan(x) ? y : isnan(y) ? x : x > y ? x : y; }
float fmaxf(float x, float y) { return isnan(x) ? y : isnan(y) ? x : x > y ? x : y; }
ld fminl(ld x, ld y) { return isnan(x) ? y : isnan(y) ? x : x < y ? x : y; }
double fmin(double x, double y) { return isnan(x) ? y : isnan(y) ? x : x < y ? x : y; }
float fminf(float x, float y) { return isnan(x) ? y : isnan(y) ? x : x < y ? x : y; }

/* not fused: the product is computed in extended precision */
ld fmal(ld x, ld y, ld z) { return x * y + z; }
double fma(double x, double y, double z) { return (double) ((ld) x * y + z); }
float fmaf(float x, float y, float z) { return (float) ((ld) x * y + z); }

/* ---- exponent manipulation ---- */

ld scalbnl(ld x, int n)
{
    if (!isfinite(x) || x == 0)
        return x;
    if (n > 40000)
        n = 40000;
    if (n < -40000)
        n = -40000;
    return x87_scale(x, (ld) n);
}

double scalbn(double x, int n)
{
    double r = (double) scalbnl(x, n);
    if (isinf(r) && isfinite(x))
        errno = ERANGE;
    return r;
}

float scalbnf(float x, int n) { return (float) scalbnl(x, n); }
ld scalblnl(ld x, long n) { return scalbnl(x, n > INT_MAX ? INT_MAX : n < INT_MIN ? INT_MIN : (int) n); }
double scalbln(double x, long n) { return scalbn(x, n > INT_MAX ? INT_MAX : n < INT_MIN ? INT_MIN : (int) n); }
float scalblnf(float x, long n) { return scalbnf(x, n > INT_MAX ? INT_MAX : n < INT_MIN ? INT_MIN : (int) n); }
ld ldexpl(ld x, int n) { return scalbnl(x, n); }
double ldexp(double x, int n) { return scalbn(x, n); }
float ldexpf(float x, int n) { return scalbnf(x, n); }

ld frexpl(ld x, int *e)
{
    union ldshape u;
    int ex;

    u.f = x;
    ex = u.i.se & 0x7fff;
    if (!ex) {
        if (!u.i.m) {
            *e = 0;
            return x;
        }
        u.f = x * 0x1p64L;
        ex = (u.i.se & 0x7fff) - 64;
    } else if (ex == 0x7fff) {
        *e = 0;
        return x;
    }
    *e = ex - 0x3ffe;
    u.f = u.f;
    u.i.se = (uint16_t) ((u.i.se & 0x8000) | 0x3ffe);
    return u.f;
}

double frexp(double x, int *e)
{
    union dshape u = { x };
    int ex = (int) (u.i >> 52 & 0x7ff);

    if (!ex) {
        if (!(u.i << 1)) {
            *e = 0;
            return x;
        }
        u.f = x * 0x1p64;
        ex = (int) (u.i >> 52 & 0x7ff) - 64;
    } else if (ex == 0x7ff) {
        *e = 0;
        return x;
    }
    *e = ex - 0x3fe;
    u.i = (u.i & 0x800fffffffffffffULL) | 0x3fe0000000000000ULL;
    return u.f;
}

float frexpf(float x, int *e)
{
    double d = frexp(x, e);
    return (float) d;
}

int ilogbl(ld x)
{
    int e;
    if (x == 0) {
        errno = EDOM;
        return FP_ILOGB0;
    }
    if (isnan(x)) {
        errno = EDOM;
        return FP_ILOGBNAN;
    }
    if (isinf(x)) {
        errno = EDOM;
        return INT_MAX;
    }
    frexpl(x, &e);
    return e - 1;
}

int ilogb(double x) { return ilogbl(x); }
int ilogbf(float x) { return ilogbl(x); }

ld logbl(ld x)
{
    if (x == 0) {
        errno = ERANGE;
        return -INFINITY;
    }
    if (!isfinite(x))
        return x * x;
    return (ld) ilogbl(x);
}

double logb(double x) { return (double) logbl(x); }
float logbf(float x) { return (float) logbl(x); }
double significand(double x) { return scalbn(x, -ilogb(x)); }

double nan(const char *s) { (void) s; return (double) NAN; }
float nanf(const char *s) { (void) s; return NAN; }
ld nanl(const char *s) { (void) s; return NAN; }

double nextafter(double x, double y)
{
    union dshape u = { x };

    if (isnan(x) || isnan(y))
        return x + y;
    if (x == y)
        return y;
    if (x == 0) {
        u.i = 1;
        u.i |= (uint64_t) signbit(y) << 63;
        return u.f;
    }
    if ((x < y) == !signbit(x))
        u.i++;
    else
        u.i--;
    if (isinf(u.f))
        errno = ERANGE;
    return u.f;
}

float nextafterf(float x, float y)
{
    union fshape u = { x };

    if (isnan(x) || isnan(y))
        return x + y;
    if (x == y)
        return y;
    if (x == 0) {
        u.i = 1u | ((uint32_t) signbit(y) << 31);
        return u.f;
    }
    if ((x < y) == !signbit(x))
        u.i++;
    else
        u.i--;
    return u.f;
}

ld nextafterl(ld x, ld y)
{
    union ldshape u;

    if (isnan(x) || isnan(y))
        return x + y;
    if (x == y)
        return y;
    u.f = x;
    if (x == 0) {
        u.i.m = 1;
        u.i.se = (uint16_t) (signbit(y) ? 0x8000 : 0);
        return u.f;
    }
    if ((x < y) == !signbit(x)) {
        if (++u.i.m == 0) {
            u.i.m = 1ULL << 63;
            u.i.se++;
        } else if (u.i.m == (1ULL << 63) && !(u.i.se & 0x7fff))
            u.i.se++;   /* denormal became normal */
    } else {
        if ((u.i.se & 0x7fff) && u.i.m == (1ULL << 63)) {
            u.i.se--;
            u.i.m = (u.i.se & 0x7fff) ? ~0ULL : (1ULL << 63) - 1;
        } else
            u.i.m--;
    }
    return u.f;
}

double nexttoward(double x, ld y) { return nextafter(x, (double) y); }
float nexttowardf(float x, ld y) { return nextafterf(x, (float) y); }
ld nexttowardl(ld x, ld y) { return nextafterl(x, y); }

/* ---- exponentials and logarithms ---- */

ld exp2l(ld x)
{
    ld n, f;

    if (isnan(x))
        return x;
    if (x > 16384)
        return INFINITY;
    if (x < -16500)
        return 0;
    n = x87_rndint(x);
    f = x - n;      /* |f| <= 0.5 */
    return x87_scale(x87_f2xm1(f) + 1, n);
}

ld expl(ld x)
{
    /* Cody-Waite: x = n*ln2 + r, exp(x) = 2^n * 2^(r*log2e) */
    static const ld ln2hi = 0.693147180559945286226764L;   /* ln2 with 40 bits */
    static const ld ln2lo = 2.319046813846299558417771e-17L;
    ld n, r;

    if (isnan(x))
        return x;
    if (x > 11357.3L)
        return INFINITY;
    if (x < -11400)
        return 0;
    n = x87_rndint(x * LOG2EL);
    r = (x - n * ln2hi) - n * ln2lo;
    return x87_scale(x87_f2xm1(r * LOG2EL) + 1, n);
}

ld exp10l(ld x)
{
    return exp2l(x * LOG2_10L);
}

ld expm1l(ld x)
{
    ld t;

    if (isnan(x))
        return x;
    if (fabsl(x) < 0.5L) {
        t = x * LOG2EL;
        return x87_f2xm1(t);
    }
    if (x < -64)
        return -1;
    return expl(x) - 1;
}

static double range_d(ld r, ld x)
{
    double d = (double) r;
    if ((isinf(d) && !isinf(x)) || (d == 0 && r != 0))
        errno = ERANGE;
    return d;
}

double exp(double x) { return range_d(expl(x), x); }
float expf(float x) { return (float) range_d(expl(x), x); }
double exp2(double x) { return range_d(exp2l(x), x); }
float exp2f(float x) { return (float) range_d(exp2l(x), x); }
double exp10(double x) { return range_d(exp10l(x), x); }
float exp10f(float x) { return (float) range_d(exp10l(x), x); }
double expm1(double x) { return range_d(expm1l(x), x); }
float expm1f(float x) { return (float) expm1l(x); }

static ld log_core(ld x, ld scale)
{
    if (isnan(x))
        return x;
    if (x < 0) {
        errno = EDOM;
        return NAN;
    }
    if (x == 0) {
        errno = ERANGE;
        return -INFINITY;
    }
    if (isinf(x))
        return x;
    return x87_yl2x(x, scale);
}

ld logl(ld x) { return log_core(x, LN2L); }
ld log2l(ld x) { return log_core(x, 1.0L); }
ld log10l(ld x) { return log_core(x, LG2L); }
double log(double x) { return (double) logl(x); }
float logf(float x) { return (float) logl(x); }
double log2(double x) { return (double) log2l(x); }
float log2f(float x) { return (float) log2l(x); }
double log10(double x) { return (double) log10l(x); }
float log10f(float x) { return (float) log10l(x); }

ld log1pl(ld x)
{
    if (isnan(x))
        return x;
    if (x == -1) {
        errno = ERANGE;
        return -INFINITY;
    }
    if (x < -1) {
        errno = EDOM;
        return NAN;
    }
    if (fabsl(x) < 0.29L)
        return x87_yl2xp1(x, LN2L);
    return logl(1 + x);
}

double log1p(double x) { return (double) log1pl(x); }
float log1pf(float x) { return (float) log1pl(x); }

/* ---- powers ---- */

static int is_int(ld y)
{
    return isfinite(y) && truncl(y) == y;
}

static int is_odd_int(ld y)
{
    return is_int(y) && fabsl(y) < 0x1p64L && fmodl(y, 2) != 0;
}

ld powl(ld x, ld y)
{
    int neg = 0;
    ld r;

    if (y == 0 || x == 1)
        return 1;
    if (isnan(x) || isnan(y))
        return x + y;
    if (x == 0) {
        if (y < 0) {
            errno = ERANGE;
            return is_odd_int(y) ? copysignl(INFINITY, x) : INFINITY;
        }
        return is_odd_int(y) ? x : 0;
    }
    if (isinf(y)) {
        ld ax = fabsl(x);
        if (ax == 1)
            return 1;
        return (ax > 1) == (y > 0) ? INFINITY : 0;
    }
    if (isinf(x)) {
        if (x < 0) {
            int odd = is_odd_int(y);
            if (y < 0)
                return odd ? -0.0L : 0;
            return odd ? -INFINITY : INFINITY;
        }
        return y < 0 ? 0 : INFINITY;
    }
    if (x < 0) {
        if (!is_int(y)) {
            errno = EDOM;
            return NAN;
        }
        neg = is_odd_int(y);
        x = -x;
    }
    if (is_int(y) && fabsl(y) <= 64) {
        /* exact for small integer powers */
        long long n = (long long) fabsl(y);
        ld b = x;
        r = 1;
        while (n) {
            if (n & 1)
                r *= b;
            b *= b;
            n >>= 1;
        }
        if (y < 0)
            r = 1 / r;
    } else {
        ld l = y * log2l(x);
        if (l > 16400)
            r = INFINITY;
        else if (l < -16500)
            r = 0;
        else
            r = exp2l(l);
    }
    return neg ? -r : r;
}

double pow(double x, double y)
{
    ld r = powl(x, y);
    double d = (double) r;

    /* overflow or underflow of a finite, nonzero base */
    if (isfinite(x) && isfinite(y) && x != 0 && (isinf(d) || d == 0))
        errno = ERANGE;
    return d;
}

float powf(float x, float y)
{
    return (float) powl(x, y);
}

ld cbrtl(ld x)
{
    ld y;

    if (!isfinite(x) || x == 0)
        return x;
    y = exp2l(log2l(fabsl(x)) / 3);
    y = y - (y * y * y - fabsl(x)) / (3 * y * y);
    return copysignl(y, x);
}

double cbrt(double x) { return (double) cbrtl(x); }
float cbrtf(float x) { return (float) cbrtl(x); }

ld hypotl(ld x, ld y)
{
    ld ax = fabsl(x), ay = fabsl(y), t;

    if (isinf(x) || isinf(y))
        return INFINITY;
    if (isnan(x) || isnan(y))
        return x + y;
    if (ax < ay) {
        t = ax;
        ax = ay;
        ay = t;
    }
    if (ax == 0)
        return 0;
    t = ay / ax;
    return ax * x87_sqrt(1 + t * t);
}

double hypot(double x, double y)
{
    ld lx = x, ly = y;
    if (isinf(x) || isinf(y))
        return INFINITY;
    return range_d(x87_sqrt(lx * lx + ly * ly), 0);
}

float hypotf(float x, float y)
{
    return (float) hypot(x, y);
}

/* ---- trigonometry ---- */

ld sinl(ld x)
{
    if (!isfinite(x)) {
        if (isinf(x))
            errno = EDOM;
        return x - x;
    }
    x = trig_arg(x);
    __asm__ ("fsin" : "+t"(x));
    return x;
}

ld cosl(ld x)
{
    if (!isfinite(x)) {
        if (isinf(x))
            errno = EDOM;
        return x - x;
    }
    x = trig_arg(x);
    __asm__ ("fcos" : "+t"(x));
    return x;
}

ld tanl(ld x)
{
    if (!isfinite(x)) {
        if (isinf(x))
            errno = EDOM;
        return x - x;
    }
    x = trig_arg(x);
    __asm__ ("fptan; fstp %%st(0)" : "+t"(x));
    return x;
}

ld atan2l(ld y, ld x)
{
    if (isnan(x) || isnan(y))
        return x + y;
    return x87_patan(y, x);
}

ld atanl(ld x)
{
    if (isnan(x))
        return x;
    return x87_patan(x, 1);
}

ld asinl(ld x)
{
    if (isnan(x))
        return x;
    if (fabsl(x) > 1) {
        errno = EDOM;
        return NAN;
    }
    return x87_patan(x, x87_sqrt((1 - x) * (1 + x)));
}

ld acosl(ld x)
{
    if (isnan(x))
        return x;
    if (fabsl(x) > 1) {
        errno = EDOM;
        return NAN;
    }
    return x87_patan(x87_sqrt((1 - x) * (1 + x)), x);
}

double sin(double x) { return (double) sinl(x); }
float sinf(float x) { return (float) sinl(x); }
double cos(double x) { return (double) cosl(x); }
float cosf(float x) { return (float) cosl(x); }
/* GNU: a gcc for Linux calls these where it finds both the sine and the cosine of a number */
void sincosl(ld x, ld *s, ld *c) { *s = sinl(x); *c = cosl(x); }
void sincos(double x, double *s, double *c) { *s = sin(x); *c = cos(x); }
void sincosf(float x, float *s, float *c) { *s = sinf(x); *c = cosf(x); }
double tan(double x) { return (double) tanl(x); }
float tanf(float x) { return (float) tanl(x); }
double atan(double x) { return (double) atanl(x); }
float atanf(float x) { return (float) atanl(x); }
double atan2(double y, double x) { return (double) atan2l(y, x); }
float atan2f(float y, float x) { return (float) atan2l(y, x); }
double asin(double x) { return (double) asinl(x); }
float asinf(float x) { return (float) asinl(x); }
double acos(double x) { return (double) acosl(x); }
float acosf(float x) { return (float) acosl(x); }

/* ---- hyperbolic ---- */

ld sinhl(ld x)
{
    ld e;
    if (!isfinite(x) || x == 0)
        return x;
    if (fabsl(x) < 0.5L) {
        e = expm1l(x);
        return (e + e / (e + 1)) / 2;
    }
    e = expl(fabsl(x));
    return copysignl((e - 1 / e) / 2, x);
}

ld coshl(ld x)
{
    ld e;
    if (isnan(x))
        return x;
    e = expl(fabsl(x));
    return (e + 1 / e) / 2;
}

ld tanhl(ld x)
{
    ld e;
    if (isnan(x) || x == 0)
        return x;
    if (fabsl(x) > 23)
        return copysignl(1, x);
    e = expm1l(2 * fabsl(x));
    return copysignl(e / (e + 2), x);
}

ld asinhl(ld x)
{
    ld a = fabsl(x);
    if (!isfinite(x) || x == 0)
        return x;
    if (a > 0x1p32L)
        return copysignl(logl(a) + LN2L, x);
    return copysignl(log1pl(a + a * a / (1 + x87_sqrt(1 + a * a))), x);
}

ld acoshl(ld x)
{
    if (isnan(x))
        return x;
    if (x < 1) {
        errno = EDOM;
        return NAN;
    }
    if (x > 0x1p32L)
        return logl(x) + LN2L;
    return logl(x + x87_sqrt(x * x - 1));
}

ld atanhl(ld x)
{
    ld a = fabsl(x);
    if (isnan(x))
        return x;
    if (a > 1) {
        errno = EDOM;
        return NAN;
    }
    if (a == 1) {
        errno = ERANGE;
        return copysignl(INFINITY, x);
    }
    return copysignl(0.5L * log1pl(2 * a / (1 - a)), x);
}

double sinh(double x) { return range_d(sinhl(x), x); }
float sinhf(float x) { return (float) sinhl(x); }
double cosh(double x) { return range_d(coshl(x), x); }
float coshf(float x) { return (float) coshl(x); }
double tanh(double x) { return (double) tanhl(x); }
float tanhf(float x) { return (float) tanhl(x); }
double asinh(double x) { return (double) asinhl(x); }
float asinhf(float x) { return (float) asinhl(x); }
double acosh(double x) { return (double) acoshl(x); }
float acoshf(float x) { return (float) acoshl(x); }
double atanh(double x) { return (double) atanhl(x); }
float atanhf(float x) { return (float) atanhl(x); }

/* ---- error and gamma functions ---- */

ld erfl(ld x)
{
    ld a = fabsl(x), sum, term, x2;
    int n;

    if (isnan(x))
        return x;
    if (a > 6)
        return copysignl(1, x);
    if (a > 2.5L)
        return copysignl(1 - erfcl(a), x);
    /* Maclaurin series: 2/sqrt(pi) * sum (-1)^n x^(2n+1) / (n! (2n+1)) */
    x2 = a * a;
    term = a;
    sum = a;
    for (n = 1; n < 200; n++) {
        term *= -x2 / n;
        sum += term / (2 * n + 1);
        if (fabsl(term / (2 * n + 1)) < 1e-22L * fabsl(sum))
            break;
    }
    return copysignl(sum * 1.128379167095512573896158903121545172L, x);
}

ld erfcl(ld x)
{
    ld a = fabsl(x), f;
    int n;

    if (isnan(x))
        return x;
    if (x < 0)
        return 2 - erfcl(-x);
    if (a < 2.5L)
        return 1 - erfl(a);
    if (a > 107)
        return 0;
    /* continued fraction: erfc(x) = exp(-x^2)/sqrt(pi) * 1/(x + 1/2/(x + 1/(x + 3/2/(x + ...)))) */
    f = a;
    for (n = 60; n >= 1; n--)
        f = a + (n / 2.0L) / f;
    return expl(-a * a) / f * 0.564189583547756286948079451560772586L;
}

double erf(double x) { return (double) erfl(x); }
float erff(float x) { return (float) erfl(x); }
double erfc(double x) { return (double) erfcl(x); }
float erfcf(float x) { return (float) erfcl(x); }

int signgam;

/* Lanczos approximation (g = 7, n = 9), ~15 digits */
static ld lanczos_lgamma_pos(ld x)
{
    static const ld c[9] = {
        0.99999999999980993227684700473478L, 676.520368121885098567009190444019L,
        -1259.13921672240287047156078755283L, 771.3234287776530788486528258894L,
        -176.61502916214059906584551354L, 12.507343278686904814458936853L,
        -0.13857109526572011689554707L, 9.984369578019570859563e-6L,
        1.50563273514931155834e-7L
    };
    ld a = c[0], t;
    int i;

    x -= 1;
    for (i = 1; i < 9; i++)
        a += c[i] / (x + i);
    t = x + 7.5L;
    return 0.918938533204672741780329736405617640L + (x + 0.5L) * logl(t) - t + logl(a);
}

ld lgammal(ld x)
{
    if (isnan(x))
        return x;
    if (isinf(x))
        return INFINITY;
    signgam = 1;
    if (x <= 0 && truncl(x) == x) {
        errno = ERANGE;
        return INFINITY;
    }
    if (x < 0.5L) {
        /* reflection: gamma(x) gamma(1-x) = pi / sin(pi x) */
        ld s = sinl(PIL * x);
        if (s < 0)
            signgam = -1;
        return logl(PIL / fabsl(s)) - lanczos_lgamma_pos(1 - x);
    }
    return lanczos_lgamma_pos(x);
}

ld tgammal(ld x)
{
    ld r;

    if (isnan(x))
        return x;
    if (x == 0) {
        errno = ERANGE;
        return copysignl(INFINITY, x);
    }
    if (x < 0 && truncl(x) == x) {
        errno = EDOM;
        return NAN;
    }
    if (x == INFINITY)
        return x;
    if (x > 0 && x < 30 && truncl(x) == x) {
        /* exact factorials */
        int n = (int) x;
        r = 1;
        while (--n > 1)
            r *= n;
        return r;
    }
    r = expl(lgammal(x));
    return signgam < 0 ? -r : r;
}

double lgamma(double x) { return (double) lgammal(x); }
float lgammaf(float x) { return (float) lgammal(x); }
double gamma(double x) { return lgamma(x); }
double tgamma(double x) { return range_d(tgammal(x), x); }
float tgammaf(float x) { return (float) tgammal(x); }

/* ---- Bessel functions of order 0 and 1 (series / asymptotic) ---- */

static ld bessel_j(int order, ld x)
{
    ld sum = 0, term, x2 = x * x / 4;
    int k;

    if (fabsl(x) > 25) {
        ld w = x - PIL / 4 - order * PI_2L;
        return x87_sqrt(2 / (PIL * fabsl(x))) * cosl(w) * (x < 0 && order ? -1 : 1);
    }
    term = order ? x / 2 : 1;
    for (k = 0; k < 200; k++) {
        sum += term;
        term *= -x2 / ((k + 1) * (ld) (k + 1 + order));
        if (fabsl(term) < 1e-21L * fabsl(sum))
            break;
    }
    return sum;
}

double j0(double x) { return (double) bessel_j(0, x); }
double j1(double x) { return (double) bessel_j(1, x); }

double y0(double x)
{
    if (x <= 0) {
        errno = EDOM;
        return x == 0 ? -INFINITY : NAN;
    }
    if (x > 25)
        return (double) (x87_sqrt(2 / (PIL * x)) * sinl(x - PIL / 4));
    {
        /* Y0 = 2/pi (ln(x/2) + gamma) J0 + series */
        ld x2 = (ld) x * x / 4, term = 1, h = 0, sum = 0;
        int k;
        for (k = 1; k < 200; k++) {
            term *= -x2 / ((ld) k * k);
            h += 1.0L / k;
            sum += -term * h;
            if (fabsl(term * h) < 1e-21L)
                break;
        }
        return (double) ((2 / PIL) * ((logl(x / 2) + 0.577215664901532860606512090082402431L) *
                                      bessel_j(0, x) + sum));
    }
}

double y1(double x)
{
    if (x <= 0) {
        errno = EDOM;
        return x == 0 ? -INFINITY : NAN;
    }
    if (x > 25)
        return (double) (x87_sqrt(2 / (PIL * x)) * sinl(x - 3 * PIL / 4));
    /* Wronskian: J1 Y0 - J0 Y1 = 2/(pi x) */
    {
        ld j0v = bessel_j(0, x), j1v = bessel_j(1, x);
        if (fabsl(j0v) < 1e-12L)
            return (double) (-(2 / (PIL * x)) / j1v * 0);
        return (double) ((j1v * y0(x) - 2 / (PIL * x)) / j0v);
    }
}
