/*
 * Host test driver: the shared cases plus randomized comparisons against
 * the host libc (printf/strtod/strtol/strftime), which is the oracle.
 * Compiled with the butos headers and the rename.h prefix: the host
 * functions are reached through the host_* wrappers in hoststubs.c.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include <regex.h>
#include "cases.h"

int host_snprintf(char *buf, size_t n, const char *fmt, ...);
double host_strtod(const char *s, char **end);
float host_strtof(const char *s, char **end);
long host_strtol(const char *s, char **end, int base);
unsigned long long host_strtoull(const char *s, char **end, int base);
char **host_environ(void);
int host_strftime_gm(char *buf, size_t n, const char *fmt, long t);
const char *host_tmpdir(void);
int host_regmatch(const char *re, int ext, const char *s, long *so, long *eo);

static uint64_t rng = 0x9e3779b97f4a7c15ULL;

static uint64_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static double rand_double(void)
{
    union { double d; uint64_t u; } x;

    switch (next() % 4) {
    case 0:     /* any finite bit pattern */
        do
            x.u = next();
        while (((x.u >> 52) & 0x7ff) == 0x7ff);
        return x.d;
    case 1:     /* small decimal-looking values, including exact ties */
        return (double) (int64_t) (next() % 2000001 - 1000000) / (double) (1 << (next() % 12));
    case 2:     /* integers */
        return (double) (int64_t) (next() % 100000000000ULL);
    default:    /* moderate magnitudes */
        {
        double m = (double) (next() >> 11) / 9007199254740992.0;
        int e = (int) (next() % 200) - 100;
        for (; e > 0; e--)
            m *= 2;
        for (; e < 0; e++)
            m /= 2;
        return m;
    }
    }
}

static void printf_oracle(void)
{
    static const char *const fmts[] = {
        "%f", "%.0f", "%.1f", "%.2f", "%.10f", "%e", "%.0e", "%.1e", "%.5e", "%.16e", "%.20e", "%.25e",
        "%g", "%.1g", "%.6g", "%.17g", "%.25g", "%#g", "%#.3g", "%+.3e", "%- 14.4f|", "%015.4e", "%G", "%E",
        "%#.0e", "%#.0f", "%.40f", "%a",
    };
    char mine[1024], theirs[1024];
    int i, k, bad = 0;

    for (i = 0; i < 40000; i++) {
        double v = rand_double();
        for (k = 0; k < (int) (sizeof fmts / sizeof fmts[0]); k++) {
            int a, b;
            if (!strcmp(fmts[k], "%a") && fpclassify(v) == FP_SUBNORMAL)
                continue;   /* host and butos normalize denormals differently */
            a = snprintf(mine, sizeof mine, fmts[k], v);
            b = host_snprintf(theirs, sizeof theirs, fmts[k], v);
            cases_checked++;
            if (a != b || strcmp(mine, theirs)) {
                if (bad++ < 10)
                    cases_fail(__FILE__, __LINE__, "printf(\"%s\", %a): \"%s\" vs host \"%s\"", fmts[k], v, mine,
                               theirs);
                else
                    cases_failed++;
            }
        }
    }
    /* integers */
    for (i = 0; i < 20000; i++) {
        long long v = (long long) next() >> (next() % 64);
        static const char *const ifmts[] = { "%lld", "%llx", "%#llo", "%+20lld", "%-8.5lld|", "%llu", "%'lld" };
        for (k = 0; k < 6; k++) {
            snprintf(mine, sizeof mine, ifmts[k], v);
            host_snprintf(theirs, sizeof theirs, ifmts[k], v);
            cases_checked++;
            if (strcmp(mine, theirs) && bad++ < 20)
                cases_fail(__FILE__, __LINE__, "printf(\"%s\"): \"%s\" vs host \"%s\"", ifmts[k], mine, theirs);
        }
    }
}

static void strtod_oracle(void)
{
    char s[128];
    int i, bad = 0;

    for (i = 0; i < 200000; i++) {
        char *e1, *e2;
        double a, b;
        float fa, fb;
        int n = 0, digits = (int) (next() % 40) + 1, j;

        switch (next() % 3) {
        case 0:     /* random digits with a random exponent */
            if (next() & 1)
                s[n++] = '-';
            for (j = 0; j < digits; j++) {
                s[n++] = (char) ('0' + next() % 10);
                if (j == 0 && (next() & 1))
                    s[n++] = '.';
            }
            n += sprintf(s + n, "e%d", (int) (next() % 700) - 350);
            break;
        case 1: {   /* the shortest representation of a random double, perturbed */
            double v = rand_double();
            n = host_snprintf(s, sizeof s, "%.*e", (int) (next() % 20), v);
            break;
        }
        default: {  /* near-halfway: 17+ digits of a random double */
            double v = rand_double();
            n = host_snprintf(s, sizeof s, "%.25e", v);
            if (n > 10 && (next() & 1))
                s[n - 6] = (char) ('0' + next() % 10);
            break;
        }
        }
        s[n] = 0;
        a = strtod(s, &e1);
        b = host_strtod(s, &e2);
        cases_checked++;
        if (memcmp(&a, &b, sizeof a) || e1 - s != e2 - s) {
            if (bad++ < 10)
                cases_fail(__FILE__, __LINE__, "strtod(\"%s\") = %a vs host %a", s, a, b);
            else
                cases_failed++;
        }
        fa = strtof(s, NULL);
        fb = host_strtof(s, NULL);
        cases_checked++;
        if (memcmp(&fa, &fb, sizeof fa)) {
            if (bad++ < 10)
                cases_fail(__FILE__, __LINE__, "strtof(\"%s\") = %a vs host %a", s, (double) fa, (double) fb);
            else
                cases_failed++;
        }
    }
    /* hex floats */
    for (i = 0; i < 20000; i++) {
        double v = rand_double(), a, b;
        host_snprintf(s, sizeof s, "%a", v);
        a = strtod(s, NULL);
        b = host_strtod(s, NULL);
        cases_checked++;
        if (memcmp(&a, &b, sizeof a) && bad++ < 20)
            cases_fail(__FILE__, __LINE__, "strtod(\"%s\") = %a vs host %a", s, a, b);
    }
    /* printf %.17g round trip through our strtod */
    for (i = 0; i < 50000; i++) {
        double v = rand_double(), a;
        snprintf(s, sizeof s, "%.17g", v);
        a = strtod(s, NULL);
        cases_checked++;
        if (memcmp(&a, &v, sizeof a) && bad++ < 30)
            cases_fail(__FILE__, __LINE__, "round trip %a -> \"%s\" -> %a", v, s, a);
    }
}

static void strtol_oracle(void)
{
    static const char *const in[] = {
        "0", "-0", "+17", "  42", "0x1A", "0X", "077", "08", "9223372036854775807", "9223372036854775808",
        "-9223372036854775808", "-9223372036854775809", "18446744073709551615", "18446744073709551616",
        "zz", "1z", "   -0x10g", "+", "-", "",
    };
    static const int bases[] = { 0, 8, 10, 16, 36 };
    size_t i, k;

    for (i = 0; i < sizeof in / sizeof in[0]; i++)
        for (k = 0; k < sizeof bases / sizeof bases[0]; k++) {
            char *e1, *e2;
            long a, b;
            unsigned long long ua, ub;
            a = strtol(in[i], &e1, bases[k]);
            b = host_strtol(in[i], &e2, bases[k]);
            cases_checked++;
            if (a != b || e1 - in[i] != e2 - in[i])
                cases_fail(__FILE__, __LINE__, "strtol(\"%s\", %d) = %ld/%d vs host %ld/%d", in[i], bases[k], a,
                           (int) (e1 - in[i]), b, (int) (e2 - in[i]));
            ua = strtoull(in[i], &e1, bases[k]);
            ub = host_strtoull(in[i], &e2, bases[k]);
            cases_checked++;
            if (ua != ub || e1 - in[i] != e2 - in[i])
                cases_fail(__FILE__, __LINE__, "strtoull(\"%s\", %d) = %llu vs host %llu", in[i], bases[k], ua, ub);
        }
}

static void strftime_oracle(void)
{
    const char *fmt = "%a %A %b %B %C %d %D %e %F %g %G %H %I %j %k %l %m %M %p %r %R %S %T %u %U %V %w %W %y %Y %c %x %X";
    char mine[512], theirs[512];
    int i, bad = 0;

    for (i = 0; i < 20000; i++) {
        time_t t = (time_t) (next() % 4102444800ULL);  /* 1970 .. 2100 */
        struct tm tm, back;
        gmtime_r(&t, &tm);
        strftime(mine, sizeof mine, fmt, &tm);
        host_strftime_gm(theirs, sizeof theirs, fmt, (long) t);
        cases_checked++;
        if (strcmp(mine, theirs) && bad++ < 10)
            cases_fail(__FILE__, __LINE__, "strftime(%ld):\n  %s\n  %s (host)", (long) t, mine, theirs);
        back = tm;
        cases_checked++;
        if (timegm(&back) != t && bad++ < 10)
            cases_fail(__FILE__, __LINE__, "timegm(gmtime(%ld)) = %ld", (long) t, (long) timegm(&back));
    }
}

/* random ERE patterns from a small grammar, whole-match position against the host */
static int gen_re(char *out, int depth)
{
    static const char *const atoms[] = { "a", "b", "c", ".", "[ab]", "[^a]", "x" };
    int n = 0, k, parts = (int) (next() % 3) + 1;

    for (k = 0; k < parts; k++) {
        if (depth < 2 && next() % 4 == 0) {
            out[n++] = '(';
            n += gen_re(out + n, depth + 1);
            if (next() & 1) {
                out[n++] = '|';
                n += gen_re(out + n, depth + 1);
            }
            out[n++] = ')';
        } else {
            const char *a = atoms[next() % 7];
            memcpy(out + n, a, strlen(a));
            n += (int) strlen(a);
        }
        switch (next() % 6) {
        case 0: out[n++] = '*'; break;
        case 1: out[n++] = '+'; break;
        case 2: out[n++] = '?'; break;
        case 3: n += sprintf(out + n, "{%d,%d}", (int) (next() % 2), (int) (next() % 2) + 2); break;
        default: break;
        }
    }
    out[n] = 0;
    return n;
}

static void regex_oracle(void)
{
    char re[256], s[32];
    int i, j, bad = 0;

    for (i = 0; i < 100000; i++) {
        regex_t r;
        regmatch_t m[1];
        long so = 0, eo = 0;
        int len = (int) (next() % 12), want, got;

        gen_re(re, 0);
        for (j = 0; j < len; j++)
            s[j] = "abcx"[next() % 4];
        s[len] = 0;
        want = host_regmatch(re, 1, s, &so, &eo);
        if (want < 0)
            continue;
        if (regcomp(&r, re, REG_EXTENDED)) {
            cases_checked++;
            if (bad++ < 10)
                cases_fail(__FILE__, __LINE__, "regcomp(\"%s\") rejected", re);
            continue;
        }
        got = regexec(&r, s, 1, m, 0) == 0;
        regfree(&r);
        if (got && want && m[0].rm_so < so) {
            /* the macOS matcher sometimes misses the leftmost match: accept
               ours if the host agrees that the pattern matches that span */
            char anch[300], sub[32];
            long so2, eo2;
            snprintf(anch, sizeof anch, "^(%s)$", re);
            memcpy(sub, s + m[0].rm_so, (size_t) (m[0].rm_eo - m[0].rm_so));
            sub[m[0].rm_eo - m[0].rm_so] = 0;
            if (host_regmatch(anch, 1, sub, &so2, &eo2) == 1)
                continue;
        }
        cases_checked++;
        if (got != want || (got && (m[0].rm_so != so || m[0].rm_eo != eo))) {
            if (bad++ < 10)
                cases_fail(__FILE__, __LINE__, "regexec(\"%s\", \"%s\") = %d [%ld,%ld), host %d [%ld,%ld)", re, s,
                           got, got ? (long) m[0].rm_so : -1L, got ? (long) m[0].rm_eo : -1L, want, so, eo);
            else
                cases_failed++;
        }
    }
}

int main(void)
{
    environ = host_environ();
    cases_run(host_tmpdir());
    printf_oracle();
    strtod_oracle();
    strtol_oracle();
    strftime_oracle();
    regex_oracle();
    printf("%s: %d checks, %d failed\n", cases_failed ? "FAIL" : "PASS", cases_checked, cases_failed);
    fflush(NULL);
    return cases_failed != 0;
}
