/* printf and echo builtins */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <inttypes.h>

static int printf_err;

/* Backslash escape at s (after the backslash); appends to out, returns chars used.
   in_b: %b / echo -e rules (\0NNN, \c). *stop set by \c */
static int escape(const char *s, struct str *out, int in_b, int *stop)
{
    int n = 0, v = 0;

    switch (*s) {
    case 'a': str_addc(out, '\a'); return 1;
    case 'b': str_addc(out, '\b'); return 1;
    case 'e':
    case 'E': str_addc(out, 033); return 1;
    case 'f': str_addc(out, '\f'); return 1;
    case 'n': str_addc(out, '\n'); return 1;
    case 'r': str_addc(out, '\r'); return 1;
    case 't': str_addc(out, '\t'); return 1;
    case 'v': str_addc(out, '\v'); return 1;
    case '\\': str_addc(out, '\\'); return 1;
    case 'c':
        if (in_b) {
            *stop = 1;
            return 1;
        }
        break;
    case 'x':
        for (n = 1; n <= 2 && isxdigit((unsigned char) s[n]); n++)
            v = v * 16 + (isdigit((unsigned char) s[n]) ? s[n] - '0' : (tolower((unsigned char) s[n]) - 'a' + 10));
        if (n == 1)
            break;
        str_addc(out, v);
        return n;
    case '0':
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
        int start = 0, max = 3;

        if (in_b && *s == '0') {
            start = 1;      /* \0NNN */
        }
        for (n = start; n < start + max && s[n] >= '0' && s[n] <= '7'; n++)
            v = v * 8 + (s[n] - '0');
        str_addc(out, v & 0xff);
        return n > 0 ? n : 1;
    }
    case '"':
    case '\'':
        if (!in_b) {
            str_addc(out, *s);
            return 1;
        }
        break;
    case '\0':
        str_addc(out, '\\');
        return 0;
    }
    str_addc(out, '\\');
    str_addc(out, *s);
    return 1;
}

static intmax_t arg_int(const char *s)
{
    char *end;
    intmax_t v;

    if (*s == '\'' || *s == '"')
        return (unsigned char) s[1];
    if (*s == '\0')
        return 0;
    errno = 0;
    v = strtoimax(s, &end, 0);
    if (*end != '\0' || errno != 0) {
        if (*end == '\0' && errno == ERANGE) {
            sh_warn("printf: %s: result too large", s);
        } else {
            /* unsigned values beyond INTMAX_MAX */
            uintmax_t u = strtoumax(s, &end, 0);

            if (*end == '\0' && end != s)
                return (intmax_t) u;
            sh_warn("printf: %s: invalid number", s);
        }
        printf_err = 1;
    }
    return v;
}

static double arg_float(const char *s)
{
    char *end;
    double v;

    if (*s == '\'' || *s == '"')
        return (unsigned char) s[1];
    if (*s == '\0')
        return 0;
    v = strtod(s, &end);
    if (*end != '\0') {
        sh_warn("printf: %s: invalid number", s);
        printf_err = 1;
    }
    return v;
}

int bltin_printf(int argc, char **argv)
{
    const char *fmt;
    char **args;
    int nargs, ai = 0, stop = 0;
    struct str out;

    if (argc > 1 && strcmp(argv[1], "--") == 0) {
        argv++;
        argc--;
    }
    if (argc < 2) {
        sh_warn("usage: printf format [arguments]");
        return 2;
    }
    printf_err = 0;
    fmt = argv[1];
    args = argv + 2;
    nargs = argc - 2;
    str_init(&out);
    do {
        int used_before = ai;

        for (const char *p = fmt; *p && !stop; p++) {
            char spec[64], buf[512];
            size_t sl = 0;
            int width_star = -1, prec_star = -1;
            char conv;
            const char *arg;

            if (*p == '\\') {
                p += escape(p + 1, &out, 0, &stop);
                continue;
            }
            if (*p != '%') {
                str_addc(&out, *p);
                continue;
            }
            if (p[1] == '%') {
                str_addc(&out, '%');
                p++;
                continue;
            }
            spec[sl++] = '%';
            p++;
            while (*p && strchr("-+ #0'", *p) && sl < 20) {
                if (*p != '\'')
                    spec[sl++] = *p;
                p++;
            }
            if (*p == '*') {
                width_star = ai < nargs ? (int) arg_int(args[ai++]) : 0;
                sl += (size_t) snprintf(spec + sl, sizeof(spec) - sl, "%d", width_star);
                p++;
            } else {
                while (isdigit((unsigned char) *p) && sl < 40)
                    spec[sl++] = *p++;
            }
            if (*p == '.') {
                spec[sl++] = *p++;
                if (*p == '*') {
                    prec_star = ai < nargs ? (int) arg_int(args[ai++]) : 0;
                    sl += (size_t) snprintf(spec + sl, sizeof(spec) - sl, "%d", prec_star);
                    p++;
                } else {
                    while (isdigit((unsigned char) *p) && sl < 50)
                        spec[sl++] = *p++;
                }
            }
            while (*p && strchr("hlLqjzt", *p))
                p++;
            conv = *p;
            if (conv == '\0') {
                sh_warn("printf: missing format character");
                str_free(&out);
                return 1;
            }
            arg = ai < nargs ? args[ai++] : NULL;
            switch (conv) {
            case 'd':
            case 'i':
                spec[sl++] = 'j';
                spec[sl++] = 'd';
                spec[sl] = '\0';
                snprintf(buf, sizeof(buf), spec, arg ? arg_int(arg) : (intmax_t) 0);
                str_adds(&out, buf);
                break;
            case 'o':
            case 'u':
            case 'x':
            case 'X':
                spec[sl++] = 'j';
                spec[sl++] = conv;
                spec[sl] = '\0';
                snprintf(buf, sizeof(buf), spec, arg ? (uintmax_t) arg_int(arg) : (uintmax_t) 0);
                str_adds(&out, buf);
                break;
            case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A':
                spec[sl++] = conv;
                spec[sl] = '\0';
                snprintf(buf, sizeof(buf), spec, arg ? arg_float(arg) : 0.0);
                str_adds(&out, buf);
                break;
            case 'c':
                spec[sl++] = 'c';
                spec[sl] = '\0';
                {
                    int n = snprintf(buf, sizeof(buf), spec, arg && arg[0] ? arg[0] : ' ');

                    if (arg && arg[0])
                        str_addn(&out, buf, n > 0 ? (size_t) n : 0);
                    else if (n > 1)
                        str_addn(&out, buf, (size_t) n - 1);   /* padding only */
                }
                break;
            case 's':
            case 'b': {
                struct str s;
                char *tmp;
                int n;

                str_init(&s);
                if (conv == 'b' && arg != NULL) {
                    for (const char *q = arg; *q && !stop; q++) {
                        if (*q == '\\')
                            q += escape(q + 1, &s, 1, &stop);
                        else
                            str_addc(&s, *q);
                    }
                } else if (arg != NULL) {
                    str_adds(&s, arg);
                }
                str_cstr(&s);
                spec[sl++] = 's';
                spec[sl] = '\0';
                n = snprintf(NULL, 0, spec, s.s);
                tmp = xmalloc((size_t) n + 1);
                snprintf(tmp, (size_t) n + 1, spec, s.s);
                str_adds(&out, tmp);
                free(tmp);
                str_free(&s);
                break;
            }
            default:
                sh_warn("printf: %%%c: invalid directive", conv);
                str_free(&out);
                return 1;
            }
        }
        if (ai == used_before)
            break;
    } while (ai < nargs && !stop);
    outn(&out1, out.s ? out.s : "", out.len);
    str_free(&out);
    return printf_err;
}

int bltin_echo(int argc, char **argv)
{
    int i = 1, newline = 1, escapes = 0, stop = 0;
    struct str out;

    for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        const char *s = argv[i] + 1;

        if (strspn(s, "neE") != strlen(s))
            break;
        for (; *s; s++) {
            if (*s == 'n')
                newline = 0;
            else if (*s == 'e')
                escapes = 1;
            else
                escapes = 0;
        }
    }
    str_init(&out);
    for (; i < argc && !stop; i++) {
        if (escapes) {
            for (const char *q = argv[i]; *q && !stop; q++) {
                if (*q == '\\')
                    q += escape(q + 1, &out, 1, &stop);
                else
                    str_addc(&out, *q);
            }
        } else {
            str_adds(&out, argv[i]);
        }
        if (i + 1 < argc && !stop)
            str_addc(&out, ' ');
    }
    if (newline && !stop)
        str_addc(&out, '\n');
    outn(&out1, out.s ? out.s : "", out.len);
    str_free(&out);
    return 0;
}
