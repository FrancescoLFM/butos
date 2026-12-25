/*
 * printf format [argument...] (POSIX): the format is reused while arguments
 * remain; conversions d i o u x X c s b f F e E g G a A and %%, flags
 * "-+ #0", '*' widths and precisions, escapes \\ \a \b \f \n \r \t \v \ooo,
 * numeric arguments may be C constants (0x1f, 017) or 'c / "c (the
 * character's value). %b expands escapes in its argument (\0ooo, \c stops).
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

static char **args;
static int consumed;    /* an argument was used in this pass over the format */
static int status;

static const char *next_arg(void)
{
    if (*args == NULL)
        return NULL;
    consumed = 1;
    return *args++;
}

/* The character value of 'c / "c, -1 when arg is not of that form */
static int char_value(const char *arg)
{
    if (arg[0] == '\'' || arg[0] == '"')
        return (unsigned char) arg[1];
    return -1;
}

static void check_number(const char *arg, const char *end)
{
    if (errno == ERANGE) {
        warnx("%s: %s", arg, strerror(ERANGE));
        status = 1;
    } else if (end == arg) {
        warnx("%s: expected numeric value", arg);
        status = 1;
    } else if (*end != '\0') {
        warnx("%s: not completely converted", arg);
        status = 1;
    }
}

static long long get_int(void)
{
    const char *arg = next_arg();
    char *end;
    long long v;
    int c;

    if (arg == NULL || *arg == '\0')
        return 0;
    if ((c = char_value(arg)) >= 0)
        return c;
    errno = 0;
    if (arg[0] == '-')
        v = strtoll(arg, &end, 0);
    else
        v = (long long) strtoull(arg, &end, 0);
    check_number(arg, end);
    return v;
}

static long double get_float(void)
{
    const char *arg = next_arg();
    char *end;
    long double v;
    int c;

    if (arg == NULL || *arg == '\0')
        return 0;
    if ((c = char_value(arg)) >= 0)
        return c;
    errno = 0;
    v = strtold(arg, &end);
    check_number(arg, end);
    return v;
}

/*
 * Decodes the escape after a backslash at *pp (advanced past it) into *out.
 * Returns 0, or 1 for \c. In %b arguments octal escapes are \0ooo, in the
 * format \ooo.
 */
static int escape(const char **pp, int in_b, int *out)
{
    const char *p = *pp;
    int c = (unsigned char) *p++;

    switch (c) {
    case 'a': c = '\a'; break;
    case 'b': c = '\b'; break;
    case 'c': *pp = p; return 1;
    case 'f': c = '\f'; break;
    case 'n': c = '\n'; break;
    case 'r': c = '\r'; break;
    case 't': c = '\t'; break;
    case 'v': c = '\v'; break;
    case '\\': case '"': case '\'': break;
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
        int max = 3;
        if (in_b) {
            if (c != '0') {     /* not an escape in %b: keep it */
                *out = -1;
                return 0;
            }
            c = 0;
        } else {
            c -= '0';
            max = 2;
        }
        for (int i = 0; i < max && *p >= '0' && *p <= '7'; i++)
            c = c * 8 + (*p++ - '0');
        c &= 0xff;
        break;
    }
    default:
        *out = -1;          /* unknown: print the backslash and the char */
        return 0;
    }
    *pp = p;
    *out = c;
    return 0;
}

/* Expands the escapes of a %b argument into a malloc'd buffer (length in *len);
   *stop is set by \c */
static char *expand_b(const char *s, size_t *len, int *stop)
{
    char *buf = cu_xmalloc(strlen(s) + 1);
    size_t n = 0;

    *stop = 0;
    while (*s) {
        int c;
        if (*s != '\\' || s[1] == '\0') {
            buf[n++] = *s++;
            continue;
        }
        s++;
        if (escape(&s, 1, &c)) {
            *stop = 1;
            break;
        }
        if (c < 0) {
            buf[n++] = '\\';
            continue;
        }
        buf[n++] = (char) c;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

/* Prints buf (len bytes, may contain NULs) honouring "-", width and precision */
static void put_padded(const char *buf, size_t len, int left, int width, int prec)
{
    if (prec >= 0 && (size_t) prec < len)
        len = (size_t) prec;
    if (!left)
        for (int i = (int) len; i < width; i++)
            putchar(' ');
    fwrite(buf, 1, len, stdout);
    if (left)
        for (int i = (int) len; i < width; i++)
            putchar(' ');
}

/* One pass over the format: 1 when \c (or %b's \c) ended the output */
static int run_format(const char *fmt)
{
    const char *p = fmt;

    while (*p) {
        char spec[64], flags[8];
        int nflags = 0, width = -1, prec = -1, left = 0, conv;

        if (*p == '\\') {
            int c;
            p++;
            if (*p == '\0') {
                putchar('\\');
                break;
            }
            if (escape(&p, 0, &c))
                return 1;
            if (c < 0) {
                putchar('\\');
                putchar(*p++);
            } else {
                putchar(c);
            }
            continue;
        }
        if (*p != '%') {
            putchar(*p++);
            continue;
        }
        p++;
        if (*p == '%') {
            putchar('%');
            p++;
            continue;
        }
        while (*p && strchr("-+ #0'", *p)) {
            if (*p == '-')
                left = 1;
            if (*p != '\'' && nflags < (int) sizeof flags - 1 && !memchr(flags, *p, (size_t) nflags))
                flags[nflags++] = *p;
            p++;
        }
        flags[nflags] = '\0';
        if (*p == '*') {
            long long w = get_int();
            p++;
            if (w < 0) {
                left = 1;
                if (!strchr(flags, '-'))
                    strcat(flags, "-");
                w = -w;
            }
            width = (int) w;
        } else {
            width = 0;
            while (*p >= '0' && *p <= '9')
                width = width * 10 + (*p++ - '0');
        }
        if (*p == '.') {
            p++;
            if (*p == '*') {
                long long pr = get_int();
                p++;
                prec = pr < 0 ? -1 : (int) pr;
            } else {
                prec = 0;
                while (*p >= '0' && *p <= '9')
                    prec = prec * 10 + (*p++ - '0');
            }
        }
        while (*p && strchr("hlLqjzt", *p))     /* length modifiers: ignored */
            p++;
        conv = (unsigned char) *p;
        if (conv == '\0') {
            warnx("%%: missing format character");
            exit(1);
        }
        p++;

        if (prec >= 0)
            snprintf(spec, sizeof spec, "%%%s%d.%d", flags, width, prec);
        else
            snprintf(spec, sizeof spec, "%%%s%d", flags, width);

        switch (conv) {
        case 'd': case 'i':
            strcat(spec, conv == 'd' ? "lld" : "lli");
            printf(spec, get_int());
            break;
        case 'o': case 'u': case 'x': case 'X': {
            size_t n = strlen(spec);
            spec[n] = 'l';
            spec[n + 1] = 'l';
            spec[n + 2] = (char) conv;
            spec[n + 3] = '\0';
            printf(spec, (unsigned long long) get_int());
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
            size_t n = strlen(spec);
            spec[n] = 'L';
            spec[n + 1] = (char) conv;
            spec[n + 2] = '\0';
            printf(spec, get_float());
            break;
        }
        case 'c': {
            const char *arg = next_arg();
            put_padded(arg ? arg : "", arg && *arg ? 1 : 0, left, width, -1);
            break;
        }
        case 's': {
            const char *arg = next_arg();
            if (arg == NULL)
                arg = "";
            put_padded(arg, strlen(arg), left, width, prec);
            break;
        }
        case 'b': {
            const char *arg = next_arg();
            size_t len;
            int stop;
            char *buf = expand_b(arg ? arg : "", &len, &stop);
            put_padded(buf, len, left, width, prec);
            free(buf);
            if (stop)
                return 1;
            break;
        }
        default:
            warnx("%%%c: invalid conversion specification", conv);
            exit(1);
        }
    }
    return 0;
}

int main(int argc, char *argv[])
{
    int i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc)
        cu_usage(1, "printf format [argument...]");
    args = argv + i + 1;
    do {
        consumed = 0;
        if (run_format(argv[i]))
            break;
    } while (*args != NULL && consumed);
    return cu_finish(status);
}
