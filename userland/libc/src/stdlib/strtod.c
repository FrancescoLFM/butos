/* Floating point conversions, correctly rounded (see src/fp/fp.c) */

#include <stdlib.h>
#include <float.h>
#include <math.h>
#include "../internal/libc.h"

static double special_d(int cls, int neg)
{
    union { double f; unsigned long long i; } u;

    u.i = cls == FP_NAN ? 0x7ff8000000000000ULL : cls == FP_INFINITE ? 0x7ff0000000000000ULL : 0;
    if (neg)
        u.i |= 1ULL << 63;
    return u.f;
}

double strtod(const char *restrict s, char **restrict end)
{
    unsigned long long m;
    int e, neg, cls;

    if (!__fp_parse(s, end, 53, -1074, 1023, &m, &e, &neg, &cls))
        return 0;
    if (cls == FP_NAN || cls == FP_INFINITE || cls == FP_ZERO)
        return special_d(cls, neg);
    return __fp_compose_d(m, e, neg);
}

float strtof(const char *restrict s, char **restrict end)
{
    unsigned long long m;
    int e, neg, cls;

    if (!__fp_parse(s, end, 24, -149, 127, &m, &e, &neg, &cls))
        return 0;
    if (cls == FP_NAN || cls == FP_INFINITE || cls == FP_ZERO)
        return (float) special_d(cls, neg);
    return __fp_compose_f(m, e, neg);
}

long double strtold(const char *restrict s, char **restrict end)
{
    unsigned long long m;
    int e, neg, cls;

#if LDBL_MANT_DIG == 64
    if (!__fp_parse(s, end, 64, -16445, 16383, &m, &e, &neg, &cls))
        return 0;
#else
    if (!__fp_parse(s, end, 53, -1074, 1023, &m, &e, &neg, &cls))
        return 0;
#endif
    if (cls == FP_NAN || cls == FP_INFINITE || cls == FP_ZERO)
        return (long double) special_d(cls, neg);
    return __fp_compose_ld(m, e, neg);
}

double atof(const char *s)
{
    return strtod(s, NULL);
}
