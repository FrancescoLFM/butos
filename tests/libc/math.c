/* libm on the x87 FPU and fenv */

#include <math.h>
#include <fenv.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include "t.h"

static int near(double a, double b)
{
    double m = fabs(b) > 1 ? fabs(b) : 1;
    return fabs(a - b) <= 1e-12 * m;
}

#define NEAR(a, b) near((double) (a), (double) (b))

int main(void)
{
    char buf[64];
    int e;
    double ip, c;
    float sf, cf;
    volatile double zero = 0.0, one = 1.0;

    CHECK(NEAR(sqrt(2) * sqrt(2), 2), "sqrt");
    CHECK(sqrt(-1) != sqrt(-1), "sqrt(-1) is NaN");
    CHECK(NEAR(sin(M_PI / 6), 0.5) && NEAR(cos(M_PI / 3), 0.5) && NEAR(tan(M_PI / 4), 1), "trig");
    sincos(M_PI / 6, &ip, &c);
    sincosf(0, &sf, &cf);
    CHECK(NEAR(ip, 0.5) && NEAR(c, cos(M_PI / 6)) && sf == 0 && cf == 1, "sincos");
    CHECK(NEAR(atan2(1, 1), M_PI / 4) && NEAR(asin(1), M_PI / 2) && NEAR(acos(0), M_PI / 2), "inverse trig");
    CHECK(NEAR(atan2(-1, -1), -3 * M_PI / 4), "atan2 quadrant");
    CHECK(NEAR(exp(1), M_E) && NEAR(log(M_E), 1) && NEAR(log10(1000), 3) && NEAR(log2(1024), 10), "exp/log");
    CHECK(NEAR(expm1(1e-10), 1e-10) && NEAR(log1p(1e-10), 1e-10), "expm1/log1p small");
    CHECK(pow(2, 10) == 1024 && pow(-2, 3) == -8 && NEAR(pow(2, 0.5), M_SQRT2) && pow(0, 0) == 1, "pow");
    CHECK(isnan(pow(-2, 0.5)), "pow domain");
    CHECK(fmod(7.5, 2) == 1.5 && fmod(-7.5, 2) == -1.5 && remainder(7, 2) == -1, "fmod/remainder");
    CHECK(floor(-1.5) == -2 && ceil(-1.5) == -1 && round(2.5) == 3 && round(-2.5) == -3 && trunc(-1.7) == -1,
          "rounding");
    CHECK(rint(2.5) == 2 && rint(3.5) == 4 && lrint(-1.5) == -2 && lround(1.5) == 2, "rint/lround");
    CHECK(frexp(8, &e) == 0.5 && e == 4 && ldexp(0.5, 4) == 8, "frexp/ldexp");
    CHECK(modf(3.25, &ip) == 0.25 && ip == 3, "modf");
    CHECK(NEAR(hypot(3, 4), 5) && NEAR(cbrt(-27), -3), "hypot/cbrt");
    CHECK(NEAR(sinh(1), 1.1752011936438014) && NEAR(cosh(1), 1.5430806348152437) &&
          NEAR(tanh(0.5), 0.46211715726000974), "hyperbolic");
    CHECK(NEAR(asinh(1), 0.88137358701954303) && NEAR(acosh(2), 1.3169578969248166) &&
          NEAR(atanh(0.5), 0.54930614433405489), "inverse hyperbolic");
    CHECK(fabs(erf(0.5) - 0.5204998778130465) < 1e-12 && fabs(erfc(3) - 2.209049699858544e-05) < 1e-15, "erf");
    CHECK(fabs(tgamma(5) - 24) < 1e-9 && fabs(lgamma(10) - 12.801827480081469) < 1e-9, "gamma");
    CHECK(isinf(one / zero) && isnan(zero / zero) && signbit(-0.0) && !signbit(0.0), "classification");
    CHECK(fpclassify(DBL_MIN / 2) == FP_SUBNORMAL && isnormal(1.0), "fpclassify");
    CHECK(nextafter(1, 2) == 1 + DBL_EPSILON && copysign(3, -0.0) == -3 && fmax(1, NAN) == 1, "misc");
    CHECK(ilogb(1024) == 10 && logb(0.25) == -2 && scalbn(1, -3) == 0.125, "ilogb/logb/scalbn");
    CHECK(sqrtf(4.0f) == 2.0f && fabsf(-1.5f) == 1.5f && NEAR(sinl(1.0L), sin(1.0)), "float/long double variants");

    snprintf(buf, sizeof buf, "%.15f %.3e %Lg", M_PI, 6.02214076e23, 1.0L / 3);
    CHECK(!strcmp(buf, "3.141592653589793 6.022e+23 0.333333"), "printf: %s", buf);
    CHECK(strtold("0.1", NULL) == 0.1L, "strtold");

    feclearexcept(FE_ALL_EXCEPT);
    {
        volatile double r = one / zero;
        (void) r;
    }
    CHECK(fetestexcept(FE_DIVBYZERO), "FE_DIVBYZERO raised");
    CHECK(fesetround(FE_UPWARD) == 0 && fegetround() == FE_UPWARD && rint(0.5) == 1, "FE_UPWARD");
    CHECK(fesetround(FE_DOWNWARD) == 0 && rint(-0.5) == -1, "FE_DOWNWARD");
    fesetround(FE_TONEAREST);
    CHECK(rint(0.5) == 0, "FE_TONEAREST");
    return t_done("math");
}
