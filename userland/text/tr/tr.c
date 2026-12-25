/*
 * tr - translate, squeeze or delete characters (POSIX). Sets accept
 * escapes (\n \t \\ \ooo ...), ranges a-z, classes [:alpha:], equivalence
 * classes [=c=] and repetitions [c*n] / [c*] (string2). With -c the
 * complement of string1 is taken in byte order.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAXSEQ 65536

struct seq {
    unsigned char c[MAXSEQ];
    size_t len;
};

static int cflag, dflag, sflag;

static void usage(void)
{
    fprintf(stderr, "usage: tr [-Ccsu] string1 string2\n"
                    "       tr [-Ccu] -d string1\n"
                    "       tr [-Ccu] -s string1\n"
                    "       tr [-Ccu] -ds string1 string2\n");
    exit(1);
}

static void die(const char *msg, const char *arg)
{
    fprintf(stderr, "tr: ");
    fprintf(stderr, msg, arg);
    fputc('\n', stderr);
    exit(1);
}

static void push(struct seq *s, int c)
{
    if (s->len >= MAXSEQ)
        die("%s", "string too long");
    s->c[s->len++] = (unsigned char) c;
}

/* One possibly escaped character at *pp */
static int get_char(const char **pp)
{
    const char *p = *pp;
    int c = (unsigned char) *p++;

    if (c == '\\' && *p) {
        c = (unsigned char) *p++;
        switch (c) {
        case 'a': c = '\a'; break;
        case 'b': c = '\b'; break;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'v': c = '\v'; break;
        default:
            if (c >= '0' && c <= '7') {
                int v = c - '0';

                for (int i = 0; i < 2 && *p >= '0' && *p <= '7'; i++)
                    v = v * 8 + (*p++ - '0');
                c = v & 0xff;
            }
        }
    }
    *pp = p;
    return c;
}

static int class_has(const char *name, size_t len, int c)
{
#define IS(n) (len == sizeof(n) - 1 && strncmp(name, n, len) == 0)
    if (IS("alnum")) return isalnum(c);
    if (IS("alpha")) return isalpha(c);
    if (IS("blank")) return c == ' ' || c == '\t';
    if (IS("cntrl")) return iscntrl(c);
    if (IS("digit")) return isdigit(c);
    if (IS("graph")) return isgraph(c);
    if (IS("lower")) return islower(c);
    if (IS("print")) return isprint(c);
    if (IS("punct")) return ispunct(c);
    if (IS("space")) return isspace(c);
    if (IS("upper")) return isupper(c);
    if (IS("xdigit")) return isxdigit(c);
#undef IS
    return -1;
}

/* Expands a set; fill_to >= 0 gives the length [c*] must reach */
static void expand(const char *s, struct seq *out, long fill_to, int is_s2)
{
    const char *p = s;
    size_t fill_pos = (size_t) -1;
    int fill_c = 0;

    out->len = 0;
    while (*p) {
        if (p[0] == '[' && p[1] == ':') {
            const char *e = strstr(p + 2, ":]");

            if (e != NULL) {
                size_t nl = (size_t) (e - (p + 2));

                if (class_has(p + 2, nl, 'a') < 0) {
                    char name[32];

                    snprintf(name, sizeof(name), "%.*s", (int) nl, p + 2);
                    die("invalid character class '%s'", name);
                }
                for (int c = 0; c < 256; c++)
                    if (class_has(p + 2, nl, c))
                        push(out, c);
                p = e + 2;
                continue;
            }
        }
        if (p[0] == '[' && p[1] == '=' && p[2] && p[3] == '=' && p[4] == ']') {
            push(out, (unsigned char) p[2]);
            p += 5;
            continue;
        }
        if (p[0] == '[' && p[1] != '\0') {
            /* [c*n] or [c*] */
            const char *q = p + 1;
            int c = get_char(&q);

            if (*q == '*') {
                const char *r = q + 1;
                long n = 0;
                int base = *r == '0' ? 8 : 10;

                while (isdigit((unsigned char) *r))
                    n = n * base + (*r++ - '0');
                if (*r == ']') {
                    if (!is_s2)
                        die("%s", "the [c*] repeat construct may not appear in string1");
                    if (n == 0) {
                        fill_pos = out->len;
                        fill_c = c;
                    } else {
                        for (long i = 0; i < n; i++)
                            push(out, c);
                    }
                    p = r + 1;
                    continue;
                }
            }
        }
        {
            int c = get_char(&p);

            if (*p == '-' && p[1] != '\0') {
                const char *q = p + 1;
                int d = get_char(&q);

                if (d < c) {
                    char r[8];

                    snprintf(r, sizeof(r), "%c-%c", c, d);
                    die("range-endpoints of '%s' are in reverse collating sequence order", r);
                }
                for (int x = c; x <= d; x++)
                    push(out, x);
                p = q;
                continue;
            }
            push(out, c);
        }
    }
    if (fill_pos != (size_t) -1) {
        size_t n = fill_to > (long) out->len ? (size_t) fill_to - out->len : 0;

        if (out->len + n > MAXSEQ)
            die("%s", "string too long");
        memmove(out->c + fill_pos + n, out->c + fill_pos, out->len - fill_pos);
        memset(out->c + fill_pos, fill_c, n);
        out->len += n;
    }
}

static struct seq s1, s2;

int main(int argc, char **argv)
{
    unsigned char in1[256] = { 0 }, in2[256] = { 0 }, map[256];
    int c, nargs, last = -1;
    char buf[8192];
    ssize_t n;

    while ((c = getopt(argc, argv, "cCdsu")) != -1) {
        switch (c) {
        case 'c': case 'C': cflag = 1; break;
        case 'd': dflag = 1; break;
        case 's': sflag = 1; break;
        case 'u': break;
        default: usage();
        }
    }
    nargs = argc - optind;
    if (nargs < 1 || nargs > 2)
        usage();
    if (dflag && !sflag && nargs != 1)
        die("%s", "extra operand: only one string may be given when deleting without squeezing");
    if (!dflag && !sflag && nargs != 2)
        die("%s", "missing operand after string1");
    if (dflag && sflag && nargs != 2)
        die("%s", "two strings must be given when both deleting and squeezing");

    expand(argv[optind], &s1, -1, 0);
    if (cflag) {
        unsigned char inset[256] = { 0 };

        for (size_t i = 0; i < s1.len; i++)
            inset[s1.c[i]] = 1;
        s1.len = 0;
        for (int x = 0; x < 256; x++)
            if (!inset[x])
                push(&s1, x);
    }
    for (size_t i = 0; i < s1.len; i++)
        in1[s1.c[i]] = 1;
    if (nargs == 2) {
        expand(argv[optind + 1], &s2, (long) s1.len, 1);
        for (size_t i = 0; i < s2.len; i++)
            in2[s2.c[i]] = 1;
    }

    for (int x = 0; x < 256; x++)
        map[x] = (unsigned char) x;
    if (!dflag && nargs == 2) {
        if (s2.len == 0 && s1.len > 0)
            die("%s", "when not truncating set1, string2 must be non-empty");
        for (size_t i = 0; i < s1.len; i++)
            map[s1.c[i]] = s2.c[i < s2.len ? i : s2.len - 1];
        /* the squeeze set is string2 */
    }

    while ((n = read(0, buf, sizeof(buf))) > 0) {
        char outb[8192];
        size_t o = 0;

        for (ssize_t i = 0; i < n; i++) {
            int ch = (unsigned char) buf[i];

            if (dflag && in1[ch])
                continue;
            ch = map[ch];
            if (sflag) {
                int sq = (nargs == 2) ? in2[ch] : in1[ch];

                if (sq && ch == last)
                    continue;
            }
            last = ch;
            outb[o++] = (char) ch;
        }
        if (o && write(1, outb, o) != (ssize_t) o) {
            fprintf(stderr, "tr: write error: %s\n", strerror(errno));
            return 1;
        }
    }
    if (n < 0) {
        fprintf(stderr, "tr: read error: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
