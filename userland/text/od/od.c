/*
 * od - dump files in octal and other formats (POSIX: -A -j -N -t -v and
 * the legacy -b -c -d -o -s -x; plus -w and the z type suffix from GNU).
 *
 * Every output line covers 16 bytes (-w to change). With several types
 * each one gets its own line, columns aligned by padding every field to
 * the same width per byte. Repeated lines are shown as "*" unless -v.
 */
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct fmt {
    char type;      /* a c d o u x f */
    int size;       /* bytes per element */
    int width;      /* printed width of one element (without separator) */
    int pad;        /* field width actually used */
    int ascii;      /* z suffix */
};

static struct fmt fmts[16];
static int nfmts;
static char abase = 'o';
static long long skip_bytes, max_bytes = -1;
static int vflag;
static int bpl = 16;    /* bytes per line */

static void die(const char *msg, const char *arg)
{
    fprintf(stderr, "od: ");
    fprintf(stderr, msg, arg);
    fputc('\n', stderr);
    exit(1);
}

static void usage(void)
{
    fprintf(stderr, "usage: od [-bcdosvx] [-A base] [-j skip] [-N count] [-t type]... [file...]\n");
    exit(1);
}

static int digits(char type, int size)
{
    switch (type) {
    case 'a': case 'c': return 3;
    case 'o': return size == 1 ? 3 : size == 2 ? 6 : size == 4 ? 11 : 22;
    case 'x': return size * 2;
    case 'u': return size == 1 ? 3 : size == 2 ? 5 : size == 4 ? 10 : 20;
    case 'd': return size == 1 ? 4 : size == 2 ? 6 : size == 4 ? 11 : 20;
    case 'f': return size == 4 ? 14 : 23;
    }
    return 0;
}

static void add_fmt(char type, int size, int ascii)
{
    if (nfmts >= (int) (sizeof(fmts) / sizeof(fmts[0])))
        die("%s", "too many types");
    fmts[nfmts].type = type;
    fmts[nfmts].size = size;
    fmts[nfmts].width = digits(type, size);
    fmts[nfmts].ascii = ascii;
    nfmts++;
}

static void parse_type(const char *s)
{
    while (*s) {
        char t = *s++;
        int size;

        switch (t) {
        case 'a': case 'c':
            size = 1;
            break;
        case 'd': case 'o': case 'u': case 'x':
            size = 4;
            if (*s == 'C') { size = 1; s++; }
            else if (*s == 'S') { size = 2; s++; }
            else if (*s == 'I') { size = 4; s++; }
            else if (*s == 'L') { size = 4; s++; }
            else if (isdigit((unsigned char) *s)) {
                size = (int) strtol(s, (char **) &s, 10);
                if (size != 1 && size != 2 && size != 4 && size != 8)
                    die("invalid type size in '%s'", s);
            }
            break;
        case 'f':
            size = 8;
            if (*s == 'F') { size = 4; s++; }
            else if (*s == 'D' || *s == 'L') { size = 8; s++; }
            else if (isdigit((unsigned char) *s)) {
                size = (int) strtol(s, (char **) &s, 10);
                if (size != 4 && size != 8)
                    die("invalid floating type size in '%s'", s);
            }
            break;
        default:
            {
                char b[2] = { t, '\0' };

                die("invalid type string '%s'", b);
            }
            return;
        }
        add_fmt(t, size, *s == 'z' ? (s++, 1) : 0);
    }
}

static long long parse_count(const char *s)
{
    char *end;
    long long v;
    int base = 10;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        base = 16;
    else if (s[0] == '0' && s[1])
        base = 8;
    v = strtoll(s, &end, base);
    if (end == s || v < 0)
        die("invalid number '%s'", s);
    if (*end == 'b' && base != 16) {
        v *= 512;
        end++;
    } else if (*end == 'k' || *end == 'K') {
        v *= 1024;
        end++;
    } else if (*end == 'm' || *end == 'M') {
        v *= 1024 * 1024;
        end++;
    }
    if (*end != '\0')
        die("invalid number '%s'", s);
    return v;
}

/* ---- input: the operands as one stream ---- */

static char **files;
static int nfiles, fidx;
static FILE *cur;
static int status;

static int next_byte(void)
{
    for (;;) {
        int c;

        if (cur == NULL) {
            const char *name;

            if (fidx >= nfiles)
                return EOF;
            name = files[fidx++];
            if (strcmp(name, "-") == 0) {
                cur = stdin;
            } else if ((cur = fopen(name, "r")) == NULL) {
                fprintf(stderr, "od: %s: %s\n", name, strerror(errno));
                status = 1;
                continue;
            }
        }
        c = getc(cur);
        if (c != EOF)
            return c;
        if (cur != stdin)
            fclose(cur);
        cur = NULL;
    }
}

static void put_addr(long long a)
{
    switch (abase) {
    case 'o': printf("%07llo", a); break;
    case 'd': printf("%07lld", a); break;
    case 'x': printf("%06llx", a); break;
    }
}

static const char *const names[] = {
    "nul", "soh", "stx", "etx", "eot", "enq", "ack", "bel", "bs", "ht", "nl", "vt", "ff", "cr", "so", "si",
    "dle", "dc1", "dc2", "dc3", "dc4", "nak", "syn", "etb", "can", "em", "sub", "esc", "fs", "gs", "rs", "us",
};

static void put_elem(const struct fmt *f, const unsigned char *p)
{
    uint64_t u = 0;
    char tmp[64];

    for (int i = f->size - 1; i >= 0; i--)
        u = (u << 8) | p[i];     /* little endian */
    switch (f->type) {
    case 'a': {
        int c = p[0] & 0x7f;

        if (c < 32)
            snprintf(tmp, sizeof(tmp), "%s", names[c]);
        else if (c == 32)
            snprintf(tmp, sizeof(tmp), "sp");
        else if (c == 127)
            snprintf(tmp, sizeof(tmp), "del");
        else
            snprintf(tmp, sizeof(tmp), "%c", c);
        break;
    }
    case 'c': {
        int c = p[0];

        switch (c) {
        case '\0': snprintf(tmp, sizeof(tmp), "\\0"); break;
        case '\a': snprintf(tmp, sizeof(tmp), "\\a"); break;
        case '\b': snprintf(tmp, sizeof(tmp), "\\b"); break;
        case '\f': snprintf(tmp, sizeof(tmp), "\\f"); break;
        case '\n': snprintf(tmp, sizeof(tmp), "\\n"); break;
        case '\r': snprintf(tmp, sizeof(tmp), "\\r"); break;
        case '\t': snprintf(tmp, sizeof(tmp), "\\t"); break;
        case '\v': snprintf(tmp, sizeof(tmp), "\\v"); break;
        default:
            if (isprint(c))
                snprintf(tmp, sizeof(tmp), "%c", c);
            else
                snprintf(tmp, sizeof(tmp), "%03o", c);
        }
        break;
    }
    case 'o':
        snprintf(tmp, sizeof(tmp), "%0*llo", f->width, (unsigned long long) u);
        break;
    case 'x':
        snprintf(tmp, sizeof(tmp), "%0*llx", f->width, (unsigned long long) u);
        break;
    case 'u':
        snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long) u);
        break;
    case 'd': {
        long long s;

        if (f->size == 8)
            s = (long long) u;
        else if (u & ((uint64_t) 1 << (f->size * 8 - 1)))
            s = (long long) u - ((long long) 1 << (f->size * 8));
        else
            s = (long long) u;
        snprintf(tmp, sizeof(tmp), "%lld", s);
        break;
    }
    case 'f':
        if (f->size == 4) {
            float x;
            uint32_t w = (uint32_t) u;

            memcpy(&x, &w, 4);
            snprintf(tmp, sizeof(tmp), "%.7g", (double) x);
        } else {
            double x;

            memcpy(&x, &u, 8);
            snprintf(tmp, sizeof(tmp), "%.16g", x);
        }
        break;
    }
    printf("%*s", f->pad, tmp);
}

static void put_line(const unsigned char *buf, int n, long long addr)
{
    for (int i = 0; i < nfmts; i++) {
        const struct fmt *f = &fmts[i];

        if (abase == 'n')
            ;
        else if (i == 0)
            put_addr(addr);
        else
            printf("%*s", abase == 'x' ? 6 : 7, "");
        for (int off = 0; off < n; off += f->size) {
            unsigned char tmp[8] = { 0 };

            memcpy(tmp, buf + off, (size_t) (n - off < f->size ? n - off : f->size));
            put_elem(f, tmp);
        }
        if (f->ascii) {
            printf("%*s  >", (bpl - n) / f->size * f->pad, "");
            for (int j = 0; j < n; j++)
                putchar(isprint(buf[j]) ? buf[j] : '.');
            putchar('<');
        }
        putchar('\n');
    }
}

int main(int argc, char **argv)
{
    unsigned char *buf, *prev;
    long long addr = 0;
    int c, have_prev = 0, starred = 0, maxsize = 1, perbyte = 0;
    char *stdin_files[] = { "-", NULL };

    while ((c = getopt(argc, argv, "A:bcdj:N:ost:vw::x")) != -1) {
        switch (c) {
        case 'A':
            if (strlen(optarg) != 1 || strchr("odxn", optarg[0]) == NULL)
                die("invalid output address radix '%s'", optarg);
            abase = optarg[0];
            break;
        case 'b': add_fmt('o', 1, 0); break;
        case 'c': add_fmt('c', 1, 0); break;
        case 'd': add_fmt('u', 2, 0); break;
        case 'o': add_fmt('o', 2, 0); break;
        case 's': add_fmt('d', 2, 0); break;
        case 'x': add_fmt('x', 2, 0); break;
        case 'j': skip_bytes = parse_count(optarg); break;
        case 'N': max_bytes = parse_count(optarg); break;
        case 't': parse_type(optarg); break;
        case 'v': vflag = 1; break;
        case 'w':
            bpl = optarg ? (int) parse_count(optarg) : 32;
            if (bpl <= 0)
                die("invalid line width '%s'", optarg ? optarg : "");
            break;
        default: usage();
        }
    }
    if (nfmts == 0)
        add_fmt('o', 2, 0);
    /* field widths: the same number of columns per byte for every type */
    for (int i = 0; i < nfmts; i++) {
        int w = (fmts[i].width + 1 + fmts[i].size - 1) / fmts[i].size;

        if (w > perbyte)
            perbyte = w;
        if (fmts[i].size > maxsize)
            maxsize = fmts[i].size;
    }
    for (int i = 0; i < nfmts; i++)
        fmts[i].pad = nfmts == 1 ? fmts[i].width + 1 : perbyte * fmts[i].size;
    if (bpl % maxsize != 0)
        bpl = (bpl / maxsize + 1) * maxsize;

    files = argv + optind;
    nfiles = argc - optind;
    if (nfiles == 0) {
        files = stdin_files;
        nfiles = 1;
    }
    for (long long i = 0; i < skip_bytes; i++) {
        if (next_byte() == EOF) {
            fprintf(stderr, "od: cannot skip past end of combined input\n");
            return 1;
        }
    }
    addr = skip_bytes;
    buf = malloc((size_t) bpl);
    prev = malloc((size_t) bpl);
    if (buf == NULL || prev == NULL)
        die("%s", "out of memory");

    for (;;) {
        int n = 0;

        while (n < bpl && (max_bytes < 0 || addr - skip_bytes + n < max_bytes)) {
            int ch = next_byte();

            if (ch == EOF)
                break;
            buf[n++] = (unsigned char) ch;
        }
        if (n == 0)
            break;
        if (!vflag && have_prev && n == bpl && memcmp(buf, prev, (size_t) bpl) == 0) {
            if (!starred)
                puts("*");
            starred = 1;
        } else {
            put_line(buf, n, addr);
            starred = 0;
        }
        memcpy(prev, buf, (size_t) n);
        have_prev = n == bpl;
        addr += n;
        if (n < bpl)
            break;
    }
    if (abase != 'n') {
        put_addr(addr);
        putchar('\n');
    }
    if (fflush(stdout) != 0)
        return 1;
    return status;
}
