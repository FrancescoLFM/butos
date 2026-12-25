/*
 * Libc test cases: pure functions (string, printf, scanf, strtod, qsort,
 * regex, fnmatch, time, getopt, ...) plus stdio and malloc. Compiled for
 * the host by `make hosttest` (with the libc symbols renamed) and for butos
 * by tests/libc (pure).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <stdint.h>
#include <inttypes.h>
#include <limits.h>
#include <float.h>
#include <errno.h>
#include <ctype.h>
#include <regex.h>
#include <fnmatch.h>
#include <time.h>
#include <getopt.h>
#include <unistd.h>
#include <libgen.h>
#include <wchar.h>
#include <locale.h>
#include <math.h>
#include "cases.h"

/* Some cases are deliberate truncations and impossible allocations */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#pragma GCC diagnostic ignored "-Wstringop-truncation"
#endif

int cases_failed, cases_checked;

void cases_fail(const char *file, int line, const char *fmt, ...)
{
    va_list ap;

    cases_failed++;
    fprintf(stderr, "FAIL %s:%d: ", file, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ---- string ---- */

static void test_string(void)
{
    char buf[64], *p, *save;
    char tok[] = "  a,b;;c  ";
    const char *hay = "hello world";

    CHECK(strlen("") == 0 && strlen("abc") == 3, "strlen");
    CHECK(strcmp("abc", "abd") < 0 && strcmp("b", "a") > 0 && !strcmp("x", "x"), "strcmp");
    CHECK(strncmp("abcx", "abcy", 3) == 0, "strncmp");
    CHECK(strcmp("\xff", "a") > 0, "strcmp unsigned");
    CHECK(strcasecmp("HeLLo", "hello") == 0 && strncasecmp("ABx", "aby", 2) == 0, "strcasecmp");
    strcpy(buf, "0123456789");
    memmove(buf + 2, buf, 5);
    CHECK(!strcmp(buf, "0101234789"), "memmove forward: %s", buf);
    strcpy(buf, "0123456789");
    memmove(buf, buf + 3, 5);
    CHECK(!memcmp(buf, "3456756789", 10), "memmove backward");
    memset(buf, 'x', 33);
    buf[33] = 0;
    CHECK(strspn(buf, "x") == 33, "memset");
    CHECK(strstr(hay, "o w") == hay + 4 && strstr(hay, "") == hay && !strstr(hay, "xyz"), "strstr");
    CHECK(strchr(hay, 'o') == hay + 4 && strrchr(hay, 'o') == hay + 7 && strchr(hay, 0) == hay + 11, "strchr");
    CHECK(memchr(hay, 'w', 11) == hay + 6 && !memchr(hay, 'w', 5), "memchr");
    CHECK(memmem(hay, 11, "rld", 3) == hay + 8, "memmem");
    CHECK(strcspn("abc,def", ",;") == 3 && strspn("aab", "a") == 2, "strspn/strcspn");
    CHECK(strpbrk("abc;d", ";,") != NULL && *strpbrk("abc;d", ";,") == ';', "strpbrk");
    p = strtok_r(tok, " ,;", &save);
    CHECK(p && !strcmp(p, "a"), "strtok_r 1");
    p = strtok_r(NULL, " ,;", &save);
    CHECK(p && !strcmp(p, "b"), "strtok_r 2");
    p = strtok_r(NULL, " ,;", &save);
    CHECK(p && !strcmp(p, "c"), "strtok_r 3");
    CHECK(strtok_r(NULL, " ,;", &save) == NULL, "strtok_r end");
    CHECK(strlcpy(buf, "abcdef", 4) == 6 && !strcmp(buf, "abc"), "strlcpy");
    CHECK(strlcat(buf, "xyz", 6) == 6 && !strcmp(buf, "abcxy"), "strlcat");
    p = strndup("abcdef", 3);
    CHECK(p && !strcmp(p, "abc"), "strndup");
    free(p);
    p = strdup("dup");
    CHECK(p && !strcmp(p, "dup"), "strdup");
    free(p);
    CHECK(!strcmp(strerror(ENOENT), "No such file or directory"), "strerror: %s", strerror(ENOENT));
    CHECK(strerror_r(EINVAL, buf, sizeof buf) == 0 && !strcmp(buf, "Invalid argument"), "strerror_r");
    CHECK(ffs(0) == 0 && ffs(8) == 4, "ffs");
    CHECK(strnlen("abcdef", 3) == 3, "strnlen");
    strcpy(buf, "abc");
    CHECK(!strcmp(strncat(buf, "defgh", 2), "abcde"), "strncat");
    memset(buf, 1, 8);
    strncpy(buf, "ab", 6);
    CHECK(buf[0] == 'a' && buf[2] == 0 && buf[5] == 0 && buf[6] == 1, "strncpy padding");
    CHECK(!strcmp(basename(strcpy(buf, "/usr/lib/")), "lib"), "basename");
    CHECK(!strcmp(dirname(strcpy(buf, "/usr/lib")), "/usr"), "dirname");
    CHECK(!strcmp(dirname(strcpy(buf, "file")), "."), "dirname .");
    CHECK(!strcmp(basename(strcpy(buf, "/")), "/"), "basename /");
}

/* ---- ctype ---- */

static void test_ctype(void)
{
    CHECK(isalpha('a') && !isalpha('1') && isdigit('7') && isspace('\t') && !isspace('x'), "ctype classes");
    CHECK(isxdigit('F') && !isxdigit('g') && ispunct('!') && isupper('Q') && islower('q'), "ctype 2");
    CHECK(toupper('a') == 'A' && tolower('Z') == 'z' && toupper('1') == '1', "toupper/tolower");
    CHECK(!isalpha(0xe9) && !isprint(0x80) && isprint(' ') && !iscntrl('a') && iscntrl(127), "ctype C locale");
    CHECK(isalnum(EOF) == 0, "ctype EOF");
}

/* ---- printf ---- */

static void expect(int line, const char *want, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    cases_checked++;
    if (strcmp(buf, want) || n != (int) strlen(want))
        cases_fail(__FILE__, line, "printf(\"%s\") = \"%s\" (%d), want \"%s\"", fmt, buf, n, want);
}

#define EXPECT(...) expect(__LINE__, __VA_ARGS__)

struct fcase {
    const char *fmt;
    double v;
    const char *want;
};

static const struct fcase float_cases[] = {
    { "%f", 0.1, "0.100000" },
    { "%.0f", 0.1, "0" },
    { "%.2f", 0.1, "0.10" },
    { "%.3f", 0.1, "0.100" },
    { "%e", 0.1, "1.000000e-01" },
    { "%.0e", 0.1, "1e-01" },
    { "%.17e", 0.1, "1.00000000000000006e-01" },
    { "%g", 0.1, "0.1" },
    { "%.10g", 0.1, "0.1" },
    { "%#g", 0.1, "0.100000" },
    { "%+.2e", 0.1, "+1.00e-01" },
    { "%12.4f", 0.1, "      0.1000" },
    { "%-12.3e", 0.1, "1.000e-01   " },
    { "%015.4f", 0.1, "0000000000.1000" },
    { "%.1f", 0.1, "0.1" },
    { "%.3g", 0.1, "0.1" },
    { "%#.0f", 0.1, "0." },
    { "%.0g", 0.1, "0.1" },
    { "%G", 0.1, "0.1" },
    { "%E", 0.1, "1.000000E-01" },
    { "%f", 1.5, "1.500000" },
    { "%.0f", 1.5, "2" },
    { "%.2f", 1.5, "1.50" },
    { "%.3f", 1.5, "1.500" },
    { "%e", 1.5, "1.500000e+00" },
    { "%.0e", 1.5, "2e+00" },
    { "%.17e", 1.5, "1.50000000000000000e+00" },
    { "%g", 1.5, "1.5" },
    { "%.10g", 1.5, "1.5" },
    { "%#g", 1.5, "1.50000" },
    { "%+.2e", 1.5, "+1.50e+00" },
    { "%12.4f", 1.5, "      1.5000" },
    { "%-12.3e", 1.5, "1.500e+00   " },
    { "%015.4f", 1.5, "0000000001.5000" },
    { "%.1f", 1.5, "1.5" },
    { "%.3g", 1.5, "1.5" },
    { "%#.0f", 1.5, "2." },
    { "%.0g", 1.5, "2" },
    { "%G", 1.5, "1.5" },
    { "%E", 1.5, "1.500000E+00" },
    { "%f", 2.5, "2.500000" },
    { "%.0f", 2.5, "2" },
    { "%.2f", 2.5, "2.50" },
    { "%.3f", 2.5, "2.500" },
    { "%e", 2.5, "2.500000e+00" },
    { "%.0e", 2.5, "2e+00" },
    { "%.17e", 2.5, "2.50000000000000000e+00" },
    { "%g", 2.5, "2.5" },
    { "%.10g", 2.5, "2.5" },
    { "%#g", 2.5, "2.50000" },
    { "%+.2e", 2.5, "+2.50e+00" },
    { "%12.4f", 2.5, "      2.5000" },
    { "%-12.3e", 2.5, "2.500e+00   " },
    { "%015.4f", 2.5, "0000000002.5000" },
    { "%.1f", 2.5, "2.5" },
    { "%.3g", 2.5, "2.5" },
    { "%#.0f", 2.5, "2." },
    { "%.0g", 2.5, "2" },
    { "%G", 2.5, "2.5" },
    { "%E", 2.5, "2.500000E+00" },
    { "%f", 0.5, "0.500000" },
    { "%.0f", 0.5, "0" },
    { "%.2f", 0.5, "0.50" },
    { "%.3f", 0.5, "0.500" },
    { "%e", 0.5, "5.000000e-01" },
    { "%.0e", 0.5, "5e-01" },
    { "%.17e", 0.5, "5.00000000000000000e-01" },
    { "%g", 0.5, "0.5" },
    { "%.10g", 0.5, "0.5" },
    { "%#g", 0.5, "0.500000" },
    { "%+.2e", 0.5, "+5.00e-01" },
    { "%12.4f", 0.5, "      0.5000" },
    { "%-12.3e", 0.5, "5.000e-01   " },
    { "%015.4f", 0.5, "0000000000.5000" },
    { "%.1f", 0.5, "0.5" },
    { "%.3g", 0.5, "0.5" },
    { "%#.0f", 0.5, "0." },
    { "%.0g", 0.5, "0.5" },
    { "%G", 0.5, "0.5" },
    { "%E", 0.5, "5.000000E-01" },
    { "%f", -0.0, "-0.000000" },
    { "%.0f", -0.0, "-0" },
    { "%.2f", -0.0, "-0.00" },
    { "%.3f", -0.0, "-0.000" },
    { "%e", -0.0, "-0.000000e+00" },
    { "%.0e", -0.0, "-0e+00" },
    { "%.17e", -0.0, "-0.00000000000000000e+00" },
    { "%g", -0.0, "-0" },
    { "%.10g", -0.0, "-0" },
    { "%#g", -0.0, "-0.00000" },
    { "%+.2e", -0.0, "-0.00e+00" },
    { "%12.4f", -0.0, "     -0.0000" },
    { "%-12.3e", -0.0, "-0.000e+00  " },
    { "%015.4f", -0.0, "-000000000.0000" },
    { "%.1f", -0.0, "-0.0" },
    { "%.3g", -0.0, "-0" },
    { "%#.0f", -0.0, "-0." },
    { "%.0g", -0.0, "-0" },
    { "%G", -0.0, "-0" },
    { "%E", -0.0, "-0.000000E+00" },
    { "%f", 123456789.125, "123456789.125000" },
    { "%.0f", 123456789.125, "123456789" },
    { "%.2f", 123456789.125, "123456789.12" },
    { "%.3f", 123456789.125, "123456789.125" },
    { "%e", 123456789.125, "1.234568e+08" },
    { "%.0e", 123456789.125, "1e+08" },
    { "%.17e", 123456789.125, "1.23456789125000000e+08" },
    { "%g", 123456789.125, "1.23457e+08" },
    { "%.10g", 123456789.125, "123456789.1" },
    { "%#g", 123456789.125, "1.23457e+08" },
    { "%+.2e", 123456789.125, "+1.23e+08" },
    { "%12.4f", 123456789.125, "123456789.1250" },
    { "%-12.3e", 123456789.125, "1.235e+08   " },
    { "%015.4f", 123456789.125, "0123456789.1250" },
    { "%.1f", 123456789.125, "123456789.1" },
    { "%.3g", 123456789.125, "1.23e+08" },
    { "%#.0f", 123456789.125, "123456789." },
    { "%.0g", 123456789.125, "1e+08" },
    { "%G", 123456789.125, "1.23457E+08" },
    { "%E", 123456789.125, "1.234568E+08" },
    { "%e", 1e300, "1.000000e+300" },
    { "%.0e", 1e300, "1e+300" },
    { "%.17e", 1e300, "1.00000000000000005e+300" },
    { "%g", 1e300, "1e+300" },
    { "%.10g", 1e300, "1e+300" },
    { "%#g", 1e300, "1.00000e+300" },
    { "%+.2e", 1e300, "+1.00e+300" },
    { "%-12.3e", 1e300, "1.000e+300  " },
    { "%.3g", 1e300, "1e+300" },
    { "%.0g", 1e300, "1e+300" },
    { "%G", 1e300, "1E+300" },
    { "%E", 1e300, "1.000000E+300" },
    { "%f", 2.2250738585072014e-308, "0.000000" },
    { "%.0f", 2.2250738585072014e-308, "0" },
    { "%.2f", 2.2250738585072014e-308, "0.00" },
    { "%.3f", 2.2250738585072014e-308, "0.000" },
    { "%e", 2.2250738585072014e-308, "2.225074e-308" },
    { "%.0e", 2.2250738585072014e-308, "2e-308" },
    { "%.17e", 2.2250738585072014e-308, "2.22507385850720138e-308" },
    { "%g", 2.2250738585072014e-308, "2.22507e-308" },
    { "%.10g", 2.2250738585072014e-308, "2.225073859e-308" },
    { "%#g", 2.2250738585072014e-308, "2.22507e-308" },
    { "%+.2e", 2.2250738585072014e-308, "+2.23e-308" },
    { "%12.4f", 2.2250738585072014e-308, "      0.0000" },
    { "%-12.3e", 2.2250738585072014e-308, "2.225e-308  " },
    { "%015.4f", 2.2250738585072014e-308, "0000000000.0000" },
    { "%.1f", 2.2250738585072014e-308, "0.0" },
    { "%.3g", 2.2250738585072014e-308, "2.23e-308" },
    { "%#.0f", 2.2250738585072014e-308, "0." },
    { "%.0g", 2.2250738585072014e-308, "2e-308" },
    { "%G", 2.2250738585072014e-308, "2.22507E-308" },
    { "%E", 2.2250738585072014e-308, "2.225074E-308" },
    { "%f", 4.9406564584124654e-324, "0.000000" },
    { "%.0f", 4.9406564584124654e-324, "0" },
    { "%.2f", 4.9406564584124654e-324, "0.00" },
    { "%.3f", 4.9406564584124654e-324, "0.000" },
    { "%e", 4.9406564584124654e-324, "4.940656e-324" },
    { "%.0e", 4.9406564584124654e-324, "5e-324" },
    { "%.17e", 4.9406564584124654e-324, "4.94065645841246544e-324" },
    { "%g", 4.9406564584124654e-324, "4.94066e-324" },
    { "%.10g", 4.9406564584124654e-324, "4.940656458e-324" },
    { "%#g", 4.9406564584124654e-324, "4.94066e-324" },
    { "%+.2e", 4.9406564584124654e-324, "+4.94e-324" },
    { "%12.4f", 4.9406564584124654e-324, "      0.0000" },
    { "%-12.3e", 4.9406564584124654e-324, "4.941e-324  " },
    { "%015.4f", 4.9406564584124654e-324, "0000000000.0000" },
    { "%.1f", 4.9406564584124654e-324, "0.0" },
    { "%.3g", 4.9406564584124654e-324, "4.94e-324" },
    { "%#.0f", 4.9406564584124654e-324, "0." },
    { "%.0g", 4.9406564584124654e-324, "5e-324" },
    { "%G", 4.9406564584124654e-324, "4.94066E-324" },
    { "%E", 4.9406564584124654e-324, "4.940656E-324" },
    { "%f", 1.0/3.0, "0.333333" },
    { "%.0f", 1.0/3.0, "0" },
    { "%.2f", 1.0/3.0, "0.33" },
    { "%.3f", 1.0/3.0, "0.333" },
    { "%e", 1.0/3.0, "3.333333e-01" },
    { "%.0e", 1.0/3.0, "3e-01" },
    { "%.17e", 1.0/3.0, "3.33333333333333315e-01" },
    { "%g", 1.0/3.0, "0.333333" },
    { "%.10g", 1.0/3.0, "0.3333333333" },
    { "%#g", 1.0/3.0, "0.333333" },
    { "%+.2e", 1.0/3.0, "+3.33e-01" },
    { "%12.4f", 1.0/3.0, "      0.3333" },
    { "%-12.3e", 1.0/3.0, "3.333e-01   " },
    { "%015.4f", 1.0/3.0, "0000000000.3333" },
    { "%.1f", 1.0/3.0, "0.3" },
    { "%.3g", 1.0/3.0, "0.333" },
    { "%#.0f", 1.0/3.0, "0." },
    { "%.0g", 1.0/3.0, "0.3" },
    { "%G", 1.0/3.0, "0.333333" },
    { "%E", 1.0/3.0, "3.333333E-01" },
    { "%f", 9.999999, "9.999999" },
    { "%.0f", 9.999999, "10" },
    { "%.2f", 9.999999, "10.00" },
    { "%.3f", 9.999999, "10.000" },
    { "%e", 9.999999, "9.999999e+00" },
    { "%.0e", 9.999999, "1e+01" },
    { "%.17e", 9.999999, "9.99999900000000075e+00" },
    { "%g", 9.999999, "10" },
    { "%.10g", 9.999999, "9.999999" },
    { "%#g", 9.999999, "10.0000" },
    { "%+.2e", 9.999999, "+1.00e+01" },
    { "%12.4f", 9.999999, "     10.0000" },
    { "%-12.3e", 9.999999, "1.000e+01   " },
    { "%015.4f", 9.999999, "0000000010.0000" },
    { "%.1f", 9.999999, "10.0" },
    { "%.3g", 9.999999, "10" },
    { "%#.0f", 9.999999, "10." },
    { "%.0g", 9.999999, "1e+01" },
    { "%G", 9.999999, "10" },
    { "%E", 9.999999, "9.999999E+00" },
    { "%f", 0.000123456, "0.000123" },
    { "%.0f", 0.000123456, "0" },
    { "%.2f", 0.000123456, "0.00" },
    { "%.3f", 0.000123456, "0.000" },
    { "%e", 0.000123456, "1.234560e-04" },
    { "%.0e", 0.000123456, "1e-04" },
    { "%.17e", 0.000123456, "1.23456000000000005e-04" },
    { "%g", 0.000123456, "0.000123456" },
    { "%.10g", 0.000123456, "0.000123456" },
    { "%#g", 0.000123456, "0.000123456" },
    { "%+.2e", 0.000123456, "+1.23e-04" },
    { "%12.4f", 0.000123456, "      0.0001" },
    { "%-12.3e", 0.000123456, "1.235e-04   " },
    { "%015.4f", 0.000123456, "0000000000.0001" },
    { "%.1f", 0.000123456, "0.0" },
    { "%.3g", 0.000123456, "0.000123" },
    { "%#.0f", 0.000123456, "0." },
    { "%.0g", 0.000123456, "0.0001" },
    { "%G", 0.000123456, "0.000123456" },
    { "%E", 0.000123456, "1.234560E-04" },
    { "%f", 1e21, "1000000000000000000000.000000" },
    { "%.0f", 1e21, "1000000000000000000000" },
    { "%.2f", 1e21, "1000000000000000000000.00" },
    { "%.3f", 1e21, "1000000000000000000000.000" },
    { "%e", 1e21, "1.000000e+21" },
    { "%.0e", 1e21, "1e+21" },
    { "%.17e", 1e21, "1.00000000000000000e+21" },
    { "%g", 1e21, "1e+21" },
    { "%.10g", 1e21, "1e+21" },
    { "%#g", 1e21, "1.00000e+21" },
    { "%+.2e", 1e21, "+1.00e+21" },
    { "%12.4f", 1e21, "1000000000000000000000.0000" },
    { "%-12.3e", 1e21, "1.000e+21   " },
    { "%015.4f", 1e21, "1000000000000000000000.0000" },
    { "%.1f", 1e21, "1000000000000000000000.0" },
    { "%.3g", 1e21, "1e+21" },
    { "%#.0f", 1e21, "1000000000000000000000." },
    { "%.0g", 1e21, "1e+21" },
    { "%G", 1e21, "1E+21" },
    { "%E", 1e21, "1.000000E+21" },
    { "%f", 1e-5, "0.000010" },
    { "%.0f", 1e-5, "0" },
    { "%.2f", 1e-5, "0.00" },
    { "%.3f", 1e-5, "0.000" },
    { "%e", 1e-5, "1.000000e-05" },
    { "%.0e", 1e-5, "1e-05" },
    { "%.17e", 1e-5, "1.00000000000000008e-05" },
    { "%g", 1e-5, "1e-05" },
    { "%.10g", 1e-5, "1e-05" },
    { "%#g", 1e-5, "1.00000e-05" },
    { "%+.2e", 1e-5, "+1.00e-05" },
    { "%12.4f", 1e-5, "      0.0000" },
    { "%-12.3e", 1e-5, "1.000e-05   " },
    { "%015.4f", 1e-5, "0000000000.0000" },
    { "%.1f", 1e-5, "0.0" },
    { "%.3g", 1e-5, "1e-05" },
    { "%#.0f", 1e-5, "0." },
    { "%.0g", 1e-5, "1e-05" },
    { "%G", 1e-5, "1E-05" },
    { "%E", 1e-5, "1.000000E-05" },
    { "%f", 100.0, "100.000000" },
    { "%.0f", 100.0, "100" },
    { "%.2f", 100.0, "100.00" },
    { "%.3f", 100.0, "100.000" },
    { "%e", 100.0, "1.000000e+02" },
    { "%.0e", 100.0, "1e+02" },
    { "%.17e", 100.0, "1.00000000000000000e+02" },
    { "%g", 100.0, "100" },
    { "%.10g", 100.0, "100" },
    { "%#g", 100.0, "100.000" },
    { "%+.2e", 100.0, "+1.00e+02" },
    { "%12.4f", 100.0, "    100.0000" },
    { "%-12.3e", 100.0, "1.000e+02   " },
    { "%015.4f", 100.0, "0000000100.0000" },
    { "%.1f", 100.0, "100.0" },
    { "%.3g", 100.0, "100" },
    { "%#.0f", 100.0, "100." },
    { "%.0g", 100.0, "1e+02" },
    { "%G", 100.0, "100" },
    { "%E", 100.0, "1.000000E+02" },
    { "%f", 0.125, "0.125000" },
    { "%.0f", 0.125, "0" },
    { "%.2f", 0.125, "0.12" },
    { "%.3f", 0.125, "0.125" },
    { "%e", 0.125, "1.250000e-01" },
    { "%.0e", 0.125, "1e-01" },
    { "%.17e", 0.125, "1.25000000000000000e-01" },
    { "%g", 0.125, "0.125" },
    { "%.10g", 0.125, "0.125" },
    { "%#g", 0.125, "0.125000" },
    { "%+.2e", 0.125, "+1.25e-01" },
    { "%12.4f", 0.125, "      0.1250" },
    { "%-12.3e", 0.125, "1.250e-01   " },
    { "%015.4f", 0.125, "0000000000.1250" },
    { "%.1f", 0.125, "0.1" },
    { "%.3g", 0.125, "0.125" },
    { "%#.0f", 0.125, "0." },
    { "%.0g", 0.125, "0.1" },
    { "%G", 0.125, "0.125" },
    { "%E", 0.125, "1.250000E-01" },
    { "%f", 0.375, "0.375000" },
    { "%.0f", 0.375, "0" },
    { "%.2f", 0.375, "0.38" },
    { "%.3f", 0.375, "0.375" },
    { "%e", 0.375, "3.750000e-01" },
    { "%.0e", 0.375, "4e-01" },
    { "%.17e", 0.375, "3.75000000000000000e-01" },
    { "%g", 0.375, "0.375" },
    { "%.10g", 0.375, "0.375" },
    { "%#g", 0.375, "0.375000" },
    { "%+.2e", 0.375, "+3.75e-01" },
    { "%12.4f", 0.375, "      0.3750" },
    { "%-12.3e", 0.375, "3.750e-01   " },
    { "%015.4f", 0.375, "0000000000.3750" },
    { "%.1f", 0.375, "0.4" },
    { "%.3g", 0.375, "0.375" },
    { "%#.0f", 0.375, "0." },
    { "%.0g", 0.375, "0.4" },
    { "%G", 0.375, "0.375" },
    { "%E", 0.375, "3.750000E-01" },
    { "%f", 1e15, "1000000000000000.000000" },
    { "%.0f", 1e15, "1000000000000000" },
    { "%.2f", 1e15, "1000000000000000.00" },
    { "%.3f", 1e15, "1000000000000000.000" },
    { "%e", 1e15, "1.000000e+15" },
    { "%.0e", 1e15, "1e+15" },
    { "%.17e", 1e15, "1.00000000000000000e+15" },
    { "%g", 1e15, "1e+15" },
    { "%.10g", 1e15, "1e+15" },
    { "%#g", 1e15, "1.00000e+15" },
    { "%+.2e", 1e15, "+1.00e+15" },
    { "%12.4f", 1e15, "1000000000000000.0000" },
    { "%-12.3e", 1e15, "1.000e+15   " },
    { "%015.4f", 1e15, "1000000000000000.0000" },
    { "%.1f", 1e15, "1000000000000000.0" },
    { "%.3g", 1e15, "1e+15" },
    { "%#.0f", 1e15, "1000000000000000." },
    { "%.0g", 1e15, "1e+15" },
    { "%G", 1e15, "1E+15" },
    { "%E", 1e15, "1.000000E+15" },
    { "%f", 1234.5, "1234.500000" },
    { "%.0f", 1234.5, "1234" },
    { "%.2f", 1234.5, "1234.50" },
    { "%.3f", 1234.5, "1234.500" },
    { "%e", 1234.5, "1.234500e+03" },
    { "%.0e", 1234.5, "1e+03" },
    { "%.17e", 1234.5, "1.23450000000000000e+03" },
    { "%g", 1234.5, "1234.5" },
    { "%.10g", 1234.5, "1234.5" },
    { "%#g", 1234.5, "1234.50" },
    { "%+.2e", 1234.5, "+1.23e+03" },
    { "%12.4f", 1234.5, "   1234.5000" },
    { "%-12.3e", 1234.5, "1.234e+03   " },
    { "%015.4f", 1234.5, "0000001234.5000" },
    { "%.1f", 1234.5, "1234.5" },
    { "%.3g", 1234.5, "1.23e+03" },
    { "%#.0f", 1234.5, "1234." },
    { "%.0g", 1234.5, "1e+03" },
    { "%G", 1234.5, "1234.5" },
    { "%E", 1234.5, "1.234500E+03" },
    { "%f", 0.045, "0.045000" },
    { "%.0f", 0.045, "0" },
    { "%.2f", 0.045, "0.04" },
    { "%.3f", 0.045, "0.045" },
    { "%e", 0.045, "4.500000e-02" },
    { "%.0e", 0.045, "4e-02" },
    { "%.17e", 0.045, "4.49999999999999983e-02" },
    { "%g", 0.045, "0.045" },
    { "%.10g", 0.045, "0.045" },
    { "%#g", 0.045, "0.0450000" },
    { "%+.2e", 0.045, "+4.50e-02" },
    { "%12.4f", 0.045, "      0.0450" },
    { "%-12.3e", 0.045, "4.500e-02   " },
    { "%015.4f", 0.045, "0000000000.0450" },
    { "%.1f", 0.045, "0.0" },
    { "%.3g", 0.045, "0.045" },
    { "%#.0f", 0.045, "0." },
    { "%.0g", 0.045, "0.04" },
    { "%G", 0.045, "0.045" },
    { "%E", 0.045, "4.500000E-02" },
    { "%e", 1.7976931348623157e308, "1.797693e+308" },
    { "%.0e", 1.7976931348623157e308, "2e+308" },
    { "%.17e", 1.7976931348623157e308, "1.79769313486231571e+308" },
    { "%g", 1.7976931348623157e308, "1.79769e+308" },
    { "%.10g", 1.7976931348623157e308, "1.797693135e+308" },
    { "%#g", 1.7976931348623157e308, "1.79769e+308" },
    { "%+.2e", 1.7976931348623157e308, "+1.80e+308" },
    { "%-12.3e", 1.7976931348623157e308, "1.798e+308  " },
    { "%.3g", 1.7976931348623157e308, "1.8e+308" },
    { "%.0g", 1.7976931348623157e308, "2e+308" },
    { "%G", 1.7976931348623157e308, "1.79769E+308" },
    { "%E", 1.7976931348623157e308, "1.797693E+308" },
};

static void test_printf(void)
{
    char buf[64];
    size_t i;
    int n, m;
    long double ld;

    EXPECT("42", "%d", 42);
    EXPECT("-42", "%i", -42);
    EXPECT("  42|42  |00042", "%4d|%-4d|%05d", 42, 42, 42);
    EXPECT("+42  42", "%+d % d", 42, 42);
    EXPECT("-2147483648", "%d", INT_MIN);
    EXPECT("4294967295", "%u", UINT_MAX);
    EXPECT("ff FF 0xff 0XFF 377 0377", "%x %X %#x %#X %o %#o", 255, 255, 255, 255, 255, 255);
    EXPECT("0", "%#x", 0);
    EXPECT("0", "%#o", 0);
    EXPECT("", "%.0d", 0);
    EXPECT("00042", "%.5d", 42);
    EXPECT("  -00042", "%8.5d", -42);
    EXPECT("-0042", "%05d", -42);
    EXPECT("18446744073709551615", "%llu", ULLONG_MAX);
    EXPECT("-9223372036854775808", "%lld", LLONG_MIN);
    EXPECT("123456789abcdef0", "%llx", 0x123456789abcdef0ULL);
    EXPECT("-1 255 65535", "%hhd %hhu %hu", 255, 255, 65535);
    EXPECT("7 8 9", "%zd %jd %td", (ssize_t) 7, (intmax_t) 8, (ptrdiff_t) 9);
    EXPECT("hello|  hel|hel  ", "%s|%5.3s|%-5.3s", "hello", "hello", "hello");
    EXPECT("(null)", "%s", (char *) NULL);
    EXPECT("x|  y", "%c|%3c", 'x', 'y');
    EXPECT("100%", "%d%%", 100);
    EXPECT("   12", "%*d", 5, 12);
    EXPECT("12   ", "%*d", -5, 12);
    EXPECT("3.14", "%.*f", 2, 3.14159);
    EXPECT("b a", "%2$s %1$s", "a", "b");
    EXPECT("  x", "%1$*2$s", "x", 3);
    EXPECT("0x1234", "%p", (void *) 0x1234);
    EXPECT("inf -inf INF nan", "%f %f %F %f", (double) INFINITY, -(double) INFINITY, (double) INFINITY, (double) NAN);
    EXPECT("      inf", "%9.2f", (double) INFINITY);
    EXPECT("0x1p+0 0x1.8p+1 -0x1p-2 0x0p+0", "%a %a %a %a", 1.0, 3.0, -0.25, 0.0);
    EXPECT("0x1.000p+0 0X1.8P+1", "%.3a %A", 1.0, 3.0);
    EXPECT("0x2p+0", "%.0a", 1.5);
    EXPECT("1.5 2.5e+10", "%Lg %Lg", (long double) 1.5, (long double) 2.5e10);
    ld = 0.1L;
    snprintf(buf, sizeof buf, "%.3Lf", ld);
    CHECK(!strcmp(buf, "0.100"), "%%Lf 0.1: %s", buf);
    EXPECT("0 0.2 0.12 4 0.000123 1e-05 123456 1.23457e+06 1.00 0.1 2e+00 4e+00",
           "%.0f %.1f %.2f %.0f %.3g %g %g %g %.2f %.15g %.0e %.0e",
           0.5, 0.25, 0.125, 3.5, 0.0001234, 1e-5, 123456.0, 1234567.0, 1.005, 0.1, 2.5, 3.5);
    for (i = 0; i < sizeof float_cases / sizeof float_cases[0]; i++) {
        const struct fcase *c = &float_cases[i];
        char out[128];
        snprintf(out, sizeof out, c->fmt, c->v);
        cases_checked++;
        if (strcmp(out, c->want))
            cases_fail(__FILE__, __LINE__, "printf(\"%s\", %.17g) = \"%s\", want \"%s\"", c->fmt, c->v, out, c->want);
    }

    /* return value and truncation */
    n = snprintf(buf, 5, "%s", "abcdefgh");
    CHECK(n == 8 && !strcmp(buf, "abcd"), "snprintf truncation %d %s", n, buf);
    n = snprintf(NULL, 0, "%d", 12345);
    CHECK(n == 5, "snprintf NULL %d", n);
    n = sprintf(buf, "%s-%d%n", "ab", 7, &m);
    CHECK(n == 4 && m == 4 && !strcmp(buf, "ab-7"), "sprintf %%n");
    {
        char *s = NULL;
        n = asprintf(&s, "%05.1f|%s", 2.25, "z");
        CHECK(n == 7 && s && !strcmp(s, "002.2|z"), "asprintf %s", s ? s : "(null)");
        free(s);
    }
}

/* ---- scanf ---- */

static void test_scanf(void)
{
    int a = 0, b = 0, n = 0, r;
    unsigned x = 0;
    long l = 0;
    double d = 0;
    float f = 0;
    char s[32] = "", t[32] = "", c3[4] = "";
    char *dyn = NULL;

    r = sscanf("12 abc 3.5", "%d %s %lf", &a, s, &d);
    CHECK(r == 3 && a == 12 && !strcmp(s, "abc") && d == 3.5, "sscanf basic r=%d", r);
    r = sscanf("0x1f 017 -9", "%i %i %i", &a, &b, &n);
    CHECK(r == 3 && a == 31 && b == 15 && n == -9, "sscanf %%i");
    r = sscanf("ff", "%x", &x);
    CHECK(r == 1 && x == 255, "sscanf %%x");
    r = sscanf("abc123def", "%[a-z]%d%n", s, &a, &n);
    CHECK(r == 2 && !strcmp(s, "abc") && a == 123 && n == 6, "sscanf %%[ r=%d", r);
    r = sscanf("key=value;rest", "%[^=]=%[^;]", s, t);
    CHECK(r == 2 && !strcmp(s, "key") && !strcmp(t, "value"), "sscanf %%[^");
    r = sscanf("12345", "%3d%d", &a, &b);
    CHECK(r == 2 && a == 123 && b == 45, "sscanf width");
    r = sscanf("1 2 3", "%*d %d %ld", &a, &l);
    CHECK(r == 2 && a == 2 && l == 3, "sscanf suppression");
    r = sscanf("xyzw", "%3c", c3);
    CHECK(r == 1 && !memcmp(c3, "xyz", 3), "sscanf %%3c");
    r = sscanf("", "%d", &a);
    CHECK(r == EOF, "sscanf empty -> EOF (%d)", r);
    r = sscanf("abc", "%d", &a);
    CHECK(r == 0, "sscanf matching failure");
    r = sscanf("1.25e2 -inf", "%f %lf", &f, &d);
    CHECK(r == 2 && f == 125.0f && d < 0 && isinf(d), "sscanf floats");
    r = sscanf("  hello world", "%ms", &dyn);
    CHECK(r == 1 && dyn && !strcmp(dyn, "hello"), "sscanf %%ms");
    free(dyn);
    r = sscanf("10%", "%d%%", &a);
    CHECK(r == 1 && a == 10, "sscanf %%%%");
    r = sscanf("a: 5", "a : %d", &a);
    CHECK(r == 1 && a == 5, "sscanf literal whitespace");
}

/* ---- strtod / strtol ---- */

static void test_strto(void)
{
    char *end;
    double d;
    float f;
    long l;
    unsigned long ul;
    long long ll;

    CHECK(strtod("0.1", NULL) == 0.1, "strtod 0.1");
    CHECK(strtod("1e23", NULL) == 1e23, "strtod 1e23");
    CHECK(strtod("2.2250738585072011e-308", NULL) == 2.2250738585072011e-308, "strtod hard case");
    CHECK(strtod("4.9406564584124654e-324", NULL) == 4.9406564584124654e-324, "strtod min denormal");
    CHECK(strtod("1.7976931348623157e308", NULL) == DBL_MAX, "strtod DBL_MAX");
    CHECK(strtod("9007199254740993", NULL) == 9007199254740992.0, "strtod ties-even");
    CHECK(strtod("0.30000000000000004", NULL) == 0.1 + 0.2, "strtod 0.3");
    errno = 0;
    d = strtod("1e400", &end);
    CHECK(d == HUGE_VAL && errno == ERANGE && !*end, "strtod overflow");
    errno = 0;
    d = strtod("1e-400", NULL);
    CHECK(d == 0 && errno == ERANGE, "strtod underflow");
    errno = 0;
    d = strtod("  -12.5e-1xyz", &end);
    CHECK(d == -1.25 && !strcmp(end, "xyz") && errno == 0, "strtod end");
    d = strtod("0x1.8p1", &end);
    CHECK(d == 3.0 && !*end, "strtod hex");
    d = strtod("0x", &end);
    CHECK(d == 0 && !strcmp(end, "x"), "strtod 0x");
    d = strtod("-INFINITY", &end);
    CHECK(isinf(d) && d < 0 && !*end, "strtod inf");
    d = strtod("nan(123)", &end);
    CHECK(isnan(d) && !*end, "strtod nan");
    d = strtod("abc", &end);
    CHECK(d == 0 && !strcmp(end, "abc"), "strtod none");
    d = strtod("1.", &end);
    CHECK(d == 1 && !*end, "strtod 1.");
    d = strtod(".5e", &end);
    CHECK(d == 0.5 && !strcmp(end, "e"), "strtod .5e");
    f = strtof("3.4028235e38", NULL);
    CHECK(f == FLT_MAX, "strtof FLT_MAX");
    f = strtof("1.17549435e-38", NULL);
    CHECK(f == FLT_MIN, "strtof FLT_MIN");
    f = strtof("0.1", NULL);
    CHECK(f == 0.1f, "strtof 0.1");
    CHECK(atof("2.5") == 2.5, "atof");

    l = strtol("  -123abc", &end, 10);
    CHECK(l == -123 && !strcmp(end, "abc"), "strtol");
    CHECK(strtol("0x7f", NULL, 0) == 127 && strtol("0755", NULL, 0) == 493 && strtol("z", NULL, 36) == 35, "strtol bases");
    CHECK(strtol("0x", &end, 16) == 0 && !strcmp(end, "x"), "strtol 0x");
    errno = 0;
    l = strtol("999999999999999999999", NULL, 10);
    CHECK(l == LONG_MAX && errno == ERANGE, "strtol overflow");
    errno = 0;
    l = strtol("-999999999999999999999", NULL, 10);
    CHECK(l == LONG_MIN && errno == ERANGE, "strtol underflow");
    ul = strtoul("-1", NULL, 10);
    CHECK(ul == ULONG_MAX, "strtoul -1");
    ll = strtoll("-9223372036854775808", NULL, 10);
    CHECK(ll == LLONG_MIN, "strtoll min");
    errno = 0;
    CHECK(strtoull("18446744073709551616", NULL, 10) == ULLONG_MAX && errno == ERANGE, "strtoull overflow");
    CHECK(atoi("  42x") == 42 && atol("-7") == -7, "atoi/atol");
    errno = 0;
    l = strtol("12", &end, 1);
    CHECK(l == 0 && errno == EINVAL, "strtol bad base");
}

/* ---- qsort / bsearch / misc stdlib ---- */

static int cmp_int(const void *a, const void *b)
{
    int x = *(const int *) a, y = *(const int *) b;
    return (x > y) - (x < y);
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

static void test_stdlib(void)
{
    static int v[2000];
    int i, sorted = 1, key, *hit;
    unsigned seed = 12345;
    const char *words[] = { "pear", "apple", "fig", "banana", "cherry", "apple" };
    div_t q;
    ldiv_t lq;

    for (i = 0; i < 2000; i++) {
        seed = seed * 1103515245u + 12345u;
        v[i] = (int) (seed >> 8) % 1000 - 500;
    }
    qsort(v, 2000, sizeof v[0], cmp_int);
    for (i = 1; i < 2000; i++)
        if (v[i - 1] > v[i])
            sorted = 0;
    CHECK(sorted, "qsort ints");
    for (i = 0; i < 2000; i++)
        v[i] = 2000 - i;
    qsort(v, 2000, sizeof v[0], cmp_int);
    CHECK(v[0] == 1 && v[1999] == 2000, "qsort reversed");
    for (i = 0; i < 2000; i++)
        v[i] = i * 2;
    key = 1000;
    hit = bsearch(&key, v, 2000, sizeof v[0], cmp_int);
    CHECK(hit && *hit == 1000, "bsearch hit");
    key = 1001;
    CHECK(!bsearch(&key, v, 2000, sizeof v[0], cmp_int), "bsearch miss");
    qsort(words, 6, sizeof words[0], cmp_str);
    CHECK(!strcmp(words[0], "apple") && !strcmp(words[1], "apple") && !strcmp(words[5], "pear"), "qsort strings");
    q = div(-7, 2);
    CHECK(q.quot == -3 && q.rem == -1, "div");
    lq = ldiv(7L, -2L);
    CHECK(lq.quot == -3 && lq.rem == 1, "ldiv");
    CHECK(abs(-5) == 5 && labs(-6L) == 6 && llabs(-7LL) == 7, "abs");
    srand(1);
    i = rand();
    srand(1);
    CHECK(rand() == i && i >= 0 && i <= RAND_MAX, "rand determinism");

    CHECK(setenv("BUTOS_T", "one", 1) == 0 && !strcmp(getenv("BUTOS_T"), "one"), "setenv");
    CHECK(setenv("BUTOS_T", "two", 0) == 0 && !strcmp(getenv("BUTOS_T"), "one"), "setenv no overwrite");
    CHECK(setenv("BUTOS_T", "two", 1) == 0 && !strcmp(getenv("BUTOS_T"), "two"), "setenv overwrite");
    CHECK(unsetenv("BUTOS_T") == 0 && getenv("BUTOS_T") == NULL, "unsetenv");
    CHECK(setenv("A=B", "x", 1) == -1 && errno == EINVAL, "setenv invalid");
}

/* ---- regex ---- */

struct rcase {
    const char *re;
    int cflags;
    const char *s;
    int match;          /* 1 match, 0 no match */
    int so0, eo0, so1, eo1;
};

static const struct rcase regex_cases[] = {
    { "a\\(b*\\)c", 0, "xabbbc", 1, 1, 6, 2, 5 },
    { "^[0-9]+$", REG_EXTENDED, "12345", 1, 0, 5, -1, -1 },
    { "^[0-9]+$", REG_EXTENDED, "12a45", 0, 0, 0, 0, 0 },
    { "x(ab|cd)+y", REG_EXTENDED, "--xabcdaby", 1, 2, 10, 7, 9 },
    { "\\(a*\\)b\\1", 0, "aabaa", 1, 0, 5, 0, 2 },
    { "HELLO", REG_ICASE, "say hello", 1, 4, 9, -1, -1 },
    { "^b", REG_NEWLINE, "a\nb", 1, 2, 3, -1, -1 },
    { "^b", 0, "a\nb", 0, 0, 0, 0, 0 },
    { "a$", REG_NEWLINE, "xa\nb", 1, 1, 2, -1, -1 },
    { "a{2,3}", REG_EXTENDED, "aaaa", 1, 0, 3, -1, -1 },
    { "a\\{2\\}", 0, "baaa", 1, 1, 3, -1, -1 },
    { "a|ab", REG_EXTENDED, "abc", 1, 0, 2, -1, -1 },
    { "(a|ab)(bc|c)", REG_EXTENDED, "abc", 1, 0, 3, -1, -1 },
    { "(a*)*", REG_EXTENDED, "b", 1, 0, 0, -1, -1 },
    { "[[:digit:]]+", REG_EXTENDED, "ab123c", 1, 2, 5, -1, -1 },
    { "[^a-c]", 0, "abcd", 1, 3, 4, -1, -1 },
    { "[]a]", 0, "x]", 1, 1, 2, -1, -1 },
    { "a.c", 0, "abc", 1, 0, 3, -1, -1 },
    { "a.c", REG_NEWLINE, "a\nc", 0, 0, 0, 0, 0 },
    { "colou?r", REG_EXTENDED, "my color", 1, 3, 8, -1, -1 },
    { "a*", 0, "", 1, 0, 0, -1, -1 },
    { "\\.txt$", 0, "file.txt", 1, 4, 8, -1, -1 },
    { "(foo|foobar)baz", REG_EXTENDED, "foobarbaz", 1, 0, 9, 0, 6 },
    { "\\<word\\>", 0, "a word here", 1, 2, 6, -1, -1 },
    { "\\bend", REG_EXTENDED, "the end", 1, 4, 7, -1, -1 },
    { "(.*)-(.*)", REG_EXTENDED, "a-b-c", 1, 0, 5, 0, 3 },
    { "[a-z]+@[a-z]+\\.com", REG_EXTENDED, "mail: bob@example.com!", 1, 6, 21, -1, -1 },
    { "x*", REG_EXTENDED, "abc", 1, 0, 0, -1, -1 },
    { "a\\|b", 0, "b", 1, 0, 1, -1, -1 },
    { "a+", 0, "a+", 1, 0, 2, -1, -1 },
};

static void test_regex(void)
{
    size_t i;
    regex_t re;
    regmatch_t m[3];
    char err[64];
    int r;

    for (i = 0; i < sizeof regex_cases / sizeof regex_cases[0]; i++) {
        const struct rcase *c = &regex_cases[i];
        r = regcomp(&re, c->re, c->cflags);
        cases_checked++;
        if (r) {
            regerror(r, &re, err, sizeof err);
            cases_fail(__FILE__, __LINE__, "regcomp(\"%s\") = %d (%s)", c->re, r, err);
            continue;
        }
        r = regexec(&re, c->s, 3, m, 0);
        cases_checked++;
        if ((r == 0) != c->match)
            cases_fail(__FILE__, __LINE__, "regexec(\"%s\", \"%s\") = %d", c->re, c->s, r);
        else if (c->match && (m[0].rm_so != c->so0 || m[0].rm_eo != c->eo0 ||
                              (c->so1 >= 0 && (m[1].rm_so != c->so1 || m[1].rm_eo != c->eo1))))
            cases_fail(__FILE__, __LINE__, "regexec(\"%s\", \"%s\"): [%d,%d) [%d,%d), want [%d,%d) [%d,%d)",
                       c->re, c->s, (int) m[0].rm_so, (int) m[0].rm_eo, (int) m[1].rm_so,
                       (int) m[1].rm_eo, c->so0, c->eo0, c->so1, c->eo1);
        regfree(&re);
    }
    CHECK(regcomp(&re, "(ab", REG_EXTENDED) == REG_EPAREN, "regcomp REG_EPAREN");
    CHECK(regcomp(&re, "[ab", REG_EXTENDED) == REG_EBRACK, "regcomp REG_EBRACK");
    CHECK(regcomp(&re, "a\\{1", 0) == REG_EBRACE, "regcomp REG_EBRACE");
    CHECK(regcomp(&re, "\\(a\\)\\2", 0) == REG_ESUBREG, "regcomp REG_ESUBREG");
    r = regcomp(&re, "b+", REG_EXTENDED | REG_NOSUB);
    CHECK(r == 0 && regexec(&re, "abbc", 0, NULL, 0) == 0 && re.re_nsub == 0, "REG_NOSUB");
    regfree(&re);
    r = regcomp(&re, "(a)(b)?", REG_EXTENDED);
    CHECK(r == 0 && re.re_nsub == 2, "re_nsub");
    r = regexec(&re, "a", 3, m, 0);
    CHECK(r == 0 && m[2].rm_so == -1 && m[2].rm_eo == -1, "unmatched group -1");
    regfree(&re);
    r = regcomp(&re, "^x", REG_EXTENDED);
    CHECK(regexec(&re, "xy", 0, NULL, REG_NOTBOL) == REG_NOMATCH, "REG_NOTBOL");
    regfree(&re);
}

/* ---- fnmatch ---- */

static void test_fnmatch(void)
{
    CHECK(fnmatch("*.c", "main.c", 0) == 0, "fnmatch *");
    CHECK(fnmatch("*.c", "main.h", 0) == FNM_NOMATCH, "fnmatch nomatch");
    CHECK(fnmatch("a?c", "abc", 0) == 0 && fnmatch("a?c", "ac", 0) != 0, "fnmatch ?");
    CHECK(fnmatch("[a-c]x", "bx", 0) == 0 && fnmatch("[!a-c]x", "bx", 0) != 0, "fnmatch brackets");
    CHECK(fnmatch("[[:digit:]]*", "9lives", 0) == 0, "fnmatch class");
    CHECK(fnmatch("*", "a/b", 0) == 0 && fnmatch("*", "a/b", FNM_PATHNAME) != 0, "fnmatch PATHNAME");
    CHECK(fnmatch("*/b", "a/b", FNM_PATHNAME) == 0, "fnmatch PATHNAME 2");
    CHECK(fnmatch("*", ".hidden", FNM_PERIOD) != 0 && fnmatch(".*", ".hidden", FNM_PERIOD) == 0, "fnmatch PERIOD");
    CHECK(fnmatch("\\*", "*", 0) == 0 && fnmatch("\\*", "x", 0) != 0, "fnmatch escape");
    CHECK(fnmatch("\\*", "\\*", FNM_NOESCAPE) == 0, "fnmatch NOESCAPE");
    CHECK(fnmatch("ABC", "abc", FNM_CASEFOLD) == 0, "fnmatch CASEFOLD");
    CHECK(fnmatch("a*b*c", "aXXbYYc", 0) == 0 && fnmatch("a*b*c", "aXXbYY", 0) != 0, "fnmatch multi *");
    CHECK(fnmatch("dir", "dir/file", FNM_LEADING_DIR) == 0, "fnmatch LEADING_DIR");
}

/* ---- time ---- */

static struct tm mk(int y, int mon, int d, int h, int mi, int s)
{
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = y - 1900;
    tm.tm_mon = mon - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    tm.tm_isdst = -1;
    return tm;
}

static void test_time(void)
{
    time_t t = 0;
    struct tm tm, *g;
    char buf[128];
    const char *end;

    g = gmtime(&t);
    CHECK(g && g->tm_year == 70 && g->tm_mon == 0 && g->tm_mday == 1 && g->tm_wday == 4 && g->tm_yday == 0,
          "gmtime(0)");
    t = 951782400;  /* 2000-02-29 */
    g = gmtime(&t);
    CHECK(g->tm_year == 100 && g->tm_mon == 1 && g->tm_mday == 29 && g->tm_wday == 2 && g->tm_yday == 59,
          "gmtime leap day");
    t = -86400;
    g = gmtime(&t);
    CHECK(g->tm_year == 69 && g->tm_mon == 11 && g->tm_mday == 31, "gmtime negative");
    tm = mk(2038, 1, 19, 3, 14, 7);
    CHECK(timegm(&tm) == 2147483647, "timegm 2038");
    tm = mk(2023, 14, 1, 0, 0, 0);  /* month 14 -> February 2024 */
    t = mktime(&tm);
    CHECK(tm.tm_year == 124 && tm.tm_mon == 1 && tm.tm_mday == 1 && t == 1706745600, "mktime normalize %ld", (long) t);
    tm = mk(2024, 3, 0, 24, 0, -1);  /* day 0 of March = Feb 29, 24:00 - 1s */
    t = timegm(&tm);
    CHECK(tm.tm_mon == 1 && tm.tm_mday == 29 && tm.tm_hour == 23 && tm.tm_min == 59 && tm.tm_sec == 59 &&
          t == 1709251199, "timegm normalize %d-%d %d:%d:%d", tm.tm_mon, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);

    t = 1709210096;  /* 2024-02-29 12:34:56 Thursday */
    gmtime_r(&t, &tm);
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S %a %A %b %B %j %U %W %V %G %g %u %w %y %C %e %D", &tm);
    CHECK(!strcmp(buf, "2024-02-29 12:34:56 Thu Thursday Feb February 060 08 09 09 2024 24 4 4 24 20 29 02/29/24"),
          "strftime: %s", buf);
    strftime(buf, sizeof buf, "%I %p %r %R %T %F %s %% %n%t|%h %k %l %z %Z", &tm);
    CHECK(!strcmp(buf, "12 PM 12:34:56 PM 12:34 12:34:56 2024-02-29 1709210096 % \n\t|Feb 12 12 +0000 UTC"),
          "strftime 2: %s", buf);
    strftime(buf, sizeof buf, "%c|%x|%X", &tm);
    CHECK(!strcmp(buf, "Thu Feb 29 12:34:56 2024|02/29/24|12:34:56"), "strftime %%c: %s", buf);
    CHECK(strftime(buf, 5, "%Y-%m-%d", &tm) == 0, "strftime overflow");
    t = 1104537600;  /* 2005-01-01: ISO week 53 of 2004 */
    gmtime_r(&t, &tm);
    strftime(buf, sizeof buf, "%G-W%V-%u %U %W", &tm);
    CHECK(!strcmp(buf, "2004-W53-6 00 00"), "strftime ISO week: %s", buf);
    CHECK(!strcmp(asctime(&tm), "Sat Jan  1 00:00:00 2005\n"), "asctime: %s", asctime(&tm));

    memset(&tm, 0, sizeof tm);
    end = strptime("2024-02-29 13:45:10 rest", "%Y-%m-%d %H:%M:%S", &tm);
    CHECK(end && !strcmp(end, " rest") && tm.tm_year == 124 && tm.tm_mon == 1 && tm.tm_mday == 29 &&
          tm.tm_hour == 13 && tm.tm_min == 45 && tm.tm_sec == 10, "strptime");
    memset(&tm, 0, sizeof tm);
    end = strptime("Mar 5 99", "%b %d %y", &tm);
    CHECK(end && !*end && tm.tm_mon == 2 && tm.tm_mday == 5 && tm.tm_year == 99, "strptime %%b %%y");
    CHECK(strptime("xx", "%d", &tm) == NULL, "strptime failure");
    CHECK(difftime(10, 4) == 6.0, "difftime");
}

/* ---- getopt ---- */

static void test_getopt(void)
{
    char a0[] = "prog", a1[] = "-a", a2[] = "-b", a3[] = "val", a4[] = "-cfoo", a5[] = "file";
    char *argv1[] = { a0, a1, a2, a3, a4, a5, NULL };
    char p0[] = "prog", p1[] = "file1", p2[] = "-a", p3[] = "file2", p4[] = "-b";
    char *argv2[] = { p0, p1, p2, p3, p4, NULL };
    char l0[] = "prog", l1[] = "--verbose", l2[] = "--name=x", l3[] = "--name", l4[] = "y",
         l5[] = "-v", l6[] = "--na", l7[] = "z", l8[] = "--bogus", l9[] = "rest";
    char *argv3[] = { l0, l1, l2, l3, l4, l5, l6, l7, l8, l9, NULL };
    char q0[] = "prog", q1[] = "-x", q2[] = "-b";
    char *argv4[] = { q0, q1, q2, NULL };
    static int flag;
    static const struct option lo[] = {
        { "verbose", no_argument, NULL, 'v' },
        { "name", required_argument, NULL, 'n' },
        { "flag", no_argument, &flag, 7 },
        { NULL, 0, NULL, 0 },
    };
    char got[64];
    int c, n = 0;

    optind = 0;
    opterr = 0;
    got[0] = 0;
    while ((c = getopt(6, argv1, "ab:c:")) != -1) {
        n += snprintf(got + n, sizeof got - (size_t) n, "%c%s,", c, optarg && c != 'a' ? optarg : "");
        optarg = NULL;
    }
    CHECK(!strcmp(got, "a,bval,cfoo,") && optind == 5, "getopt: %s optind=%d", got, optind);

    optind = 0;
    n = 0;
    got[0] = 0;
    while ((c = getopt_long(5, argv2, "ab", lo, NULL)) != -1)
        n += snprintf(got + n, sizeof got - (size_t) n, "%c", c);
    CHECK(!strcmp(got, "ab") && optind == 3 && !strcmp(argv2[3], "file1") && !strcmp(argv2[4], "file2") &&
          !strcmp(argv2[1], "-a"), "getopt_long permute: %s optind=%d argv=%s %s %s %s", got, optind,
          argv2[1], argv2[2], argv2[3], argv2[4]);

    optind = 0;
    n = 0;
    got[0] = 0;
    while ((c = getopt_long(10, argv3, "vn:", lo, NULL)) != -1)
        n += snprintf(got + n, sizeof got - (size_t) n, "%c%s,", c, c == 'n' ? optarg : "");
    CHECK(!strcmp(got, "v,nx,ny,v,nz,?,") && optind == 9 && !strcmp(argv3[9], "rest"),
          "getopt_long: %s optind=%d", got, optind);

    optind = 0;
    c = getopt(3, argv4, "+ab");
    CHECK(c == '?' && optopt == 'x', "getopt unknown");
    c = getopt(3, argv4, "+ab");
    CHECK(c == 'b', "getopt after unknown");
    optind = 0;
    opterr = 1;
}

/* ---- wide chars / locale ---- */

static void test_wchar(void)
{
    const char *s = "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80";   /* a é € 😀 */
    wchar_t w[8];
    char back[16];
    size_t n;
    mbstate_t st;
    wchar_t wc;

    n = mbstowcs(w, s, 8);
    CHECK(n == 4 && w[0] == 'a' && w[1] == 0xe9 && w[2] == 0x20ac && w[3] == 0x1f600, "mbstowcs");
    n = wcstombs(back, w, sizeof back);
    CHECK(n == 10 && !strcmp(back, s), "wcstombs");
    memset(&st, 0, sizeof st);
    CHECK(mbrtowc(&wc, "\xe2\x82", 2, &st) == (size_t) -2 && mbrtowc(&wc, "\xac", 1, &st) == 1 && wc == 0x20ac,
          "mbrtowc partial");
    memset(&st, 0, sizeof st);
    CHECK(mbrtowc(&wc, "\xff", 1, &st) == (size_t) -1 && errno == EILSEQ, "mbrtowc invalid");
    CHECK(wcwidth(0x4e00) == 2 && wcwidth('a') == 1 && wcwidth(0x301) == 0, "wcwidth");
    CHECK(wcslen(L"abc") == 3 && wcscmp(L"a", L"b") < 0, "wcs");
    CHECK(setlocale(LC_ALL, "") != NULL && setlocale(LC_ALL, "C") != NULL && !strcmp(localeconv()->decimal_point, "."),
          "setlocale");
}

/* ---- malloc ---- */

static void test_malloc(void)
{
    enum { N = 512 };
    static unsigned char *p[N];
    static size_t sz[N];
    unsigned seed = 7;
    int i, round, ok = 1;
    void *a;

    for (round = 0; round < 20000; round++) {
        size_t j, k;
        seed = seed * 1103515245u + 12345u;
        i = (int) ((seed >> 16) % N);
        if (p[i]) {
            for (j = 0; j < sz[i]; j++)
                if (p[i][j] != (unsigned char) (i + j)) {
                    ok = 0;
                    break;
                }
            if (seed & 0x10000) {
                free(p[i]);
                p[i] = NULL;
                continue;
            }
            k = (seed >> 3) % 3000 + 1;
            p[i] = realloc(p[i], k);
            if (!p[i]) {
                ok = 0;
                break;
            }
            for (j = sz[i]; j < k; j++)
                p[i][j] = (unsigned char) (i + j);
            sz[i] = k;
        } else {
            k = (seed >> 4) % ((seed & 0x100) ? 70000 : 300) + 1;
            p[i] = malloc(k);
            if (!p[i]) {
                ok = 0;
                break;
            }
            CHECK(((uintptr_t) p[i] & 15) == 0, "malloc alignment");
            for (j = 0; j < k; j++)
                p[i][j] = (unsigned char) (i + j);
            sz[i] = k;
        }
    }
    CHECK(ok, "malloc/realloc stress: data corrupted");
    for (i = 0; i < N; i++) {
        free(p[i]);
        p[i] = NULL;
    }
    {
        unsigned char *z = calloc(1000, 100);
        size_t j;
        int zero = 1;
        CHECK(z != NULL, "calloc");
        for (j = 0; z && j < 100000; j++)
            if (z[j])
                zero = 0;
        CHECK(zero, "calloc zeroed");
        free(z);
    }
    a = malloc(4 << 20);
    CHECK(a != NULL, "malloc 4 MiB");
    memset(a, 0x5a, 4 << 20);
    a = realloc(a, 8 << 20);
    CHECK(a && ((unsigned char *) a)[(4 << 20) - 1] == 0x5a, "realloc 8 MiB keeps data");
    free(a);
    CHECK(posix_memalign(&a, 4096, 100) == 0 && ((uintptr_t) a & 4095) == 0, "posix_memalign");
    free(a);
    a = aligned_alloc(64, 128);
    CHECK(a && ((uintptr_t) a & 63) == 0, "aligned_alloc");
    free(a);
    {
        /* through pointers: the compiler must not reason about these calls */
        void *(*volatile mf)(size_t) = malloc;
        void *(*volatile cf)(size_t, size_t) = calloc;
        volatile size_t huge = SIZE_MAX - 4096, half = SIZE_MAX / 2;
        CHECK(mf(huge) == NULL && errno == ENOMEM, "malloc huge");
        CHECK(cf(half, 4) == NULL && errno == ENOMEM, "calloc overflow");
    }
    free(NULL);
}

/* ---- stdio ---- */

static void test_stdio(const char *tmpdir)
{
    char path[256], line[128], *lp = NULL;
    size_t cap = 0;
    FILE *f;
    int c, i;
    long pos;
    ssize_t n;
    static char big[10008];

    snprintf(path, sizeof path, "%s/lc%d.txt", tmpdir, (int) getpid() % 100000);
    f = fopen(path, "w+");
    CHECK(f != NULL, "fopen w+ %s: %s", path, strerror(errno));
    if (!f)
        return;
    CHECK(fprintf(f, "line one\nline %d\n", 2) == 16, "fprintf to file");
    for (i = 0; i < 1000; i++)
        fputs("0123456789", f);
    fputc('\n', f);
    rewind(f);
    CHECK(fgets(line, sizeof line, f) && !strcmp(line, "line one\n"), "fgets");
    c = fgetc(f);
    CHECK(c == 'l' && ungetc('L', f) == 'L' && fgetc(f) == 'L', "ungetc");
    n = getline(&lp, &cap, f);
    CHECK(n == 6 && !strcmp(lp, "ine 2\n"), "getline");
    CHECK(fread(big, 1, 10001, f) == 10001 && big[9999] == '9', "fread big");
    CHECK(fgetc(f) == EOF && feof(f), "EOF");
    clearerr(f);
    CHECK(!feof(f), "clearerr");
    CHECK(fseek(f, 5, SEEK_SET) == 0 && (pos = ftell(f)) == 5, "fseek/ftell");
    CHECK(fgetc(f) == 'o', "read after seek");
    CHECK(fseek(f, -2, SEEK_END) == 0 && fgetc(f) == '9', "SEEK_END");
    CHECK(fseek(f, 0, SEEK_SET) == 0 && fputs("LINE", f) >= 0 && fflush(f) == 0, "overwrite");
    rewind(f);
    CHECK(fgets(line, sizeof line, f) && !strcmp(line, "LINE one\n"), "after overwrite: %s", line);
    CHECK(fclose(f) == 0, "fclose");
    free(lp);

    f = fopen(path, "a");
    CHECK(f && fputs("tail\n", f) >= 0 && fclose(f) == 0, "append");
    f = fopen(path, "r");
    CHECK(f && fseek(f, -5, SEEK_END) == 0 && fgets(line, sizeof line, f) && !strcmp(line, "tail\n"), "appended");
    if (f)
        fclose(f);
    f = fopen(path, "r");
    CHECK(f && fputc('x', f) == EOF && ferror(f), "write on read-only stream fails");
    if (f)
        fclose(f);
    CHECK(remove(path) == 0, "remove");
    CHECK(fopen(path, "r") == NULL && errno == ENOENT, "fopen missing -> ENOENT");

    {
        char mem[32];
        char *ms = NULL;
        size_t msz = 0;
        FILE *m = fmemopen(mem, sizeof mem, "w+");
        CHECK(m != NULL, "fmemopen");
        if (m) {
            fprintf(m, "%d-%s", 12, "ab");
            fflush(m);
            CHECK(!strcmp(mem, "12-ab"), "fmemopen contents");
            rewind(m);
            CHECK(fscanf(m, "%d", &i) == 1 && i == 12, "fscanf on memstream");
            fclose(m);
        }
        m = open_memstream(&ms, &msz);
        CHECK(m != NULL, "open_memstream");
        if (m) {
            for (i = 0; i < 1000; i++)
                fprintf(m, "%d,", i);
            fclose(m);
            CHECK(ms && msz == strlen(ms) && msz == 3890 && !strncmp(ms, "0,1,2,", 6), "open_memstream size %zu",
                  msz);
            free(ms);
        }
    }
    {
        char sb[16];
        FILE *s = fmemopen(sb, sizeof sb, "r");
        (void) s;
        if (s)
            fclose(s);
    }
}

int cases_run(const char *tmpdir)
{
    test_string();
    test_ctype();
    test_printf();
    test_scanf();
    test_strto();
    test_stdlib();
    test_regex();
    test_fnmatch();
    test_time();
    test_getopt();
    test_wchar();
    test_malloc();
    test_stdio(tmpdir);
    return cases_failed;
}
