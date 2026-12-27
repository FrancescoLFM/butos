/*
 * hexdump - display file contents in hexadecimal, decimal, octal or ASCII
 * (the BSD/util-linux formats: default 2-byte hex words, -b -c -C -d -o -x;
 * -n length, -s offset, -v). Several format options print one line each
 * per 16 bytes. Repeated lines are replaced by "*" unless -v.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { F_DEFAULT, F_CANON, F_OCT1, F_CHAR, F_DEC2, F_OCT2, F_HEX2 };

static int fmts[16], nfmts;
static long long skip, length = -1;
static int vflag;

static void usage(void)
{
    fprintf(stderr, "usage: hexdump [-bcCdovx] [-n length] [-s offset] [file...]\n");
    exit(1);
}

static long long number(const char *s)
{
    char *end;
    long long v = strtoll(s, &end, 0);

    if (end == s || v < 0) {
        fprintf(stderr, "hexdump: invalid number '%s'\n", s);
        exit(1);
    }
    if (*end == 'b') {
        v *= 512;
        end++;
    } else if (*end == 'k') {
        v *= 1024;
        end++;
    } else if (*end == 'm') {
        v *= 1048576;
        end++;
    }
    if (*end != '\0') {
        fprintf(stderr, "hexdump: invalid number '%s'\n", s);
        exit(1);
    }
    return v;
}

static char **files;
static int nfiles, fidx, status;
static FILE *cur;

static int next_byte(void)
{
    for (;;) {
        int c;

        if (cur == NULL) {
            if (fidx >= nfiles)
                return EOF;
            if (strcmp(files[fidx], "-") == 0) {
                cur = stdin;
            } else if ((cur = fopen(files[fidx], "r")) == NULL) {
                fprintf(stderr, "hexdump: %s: %s\n", files[fidx], strerror(errno));
                status = 1;
                fidx++;
                continue;
            }
            fidx++;
        }
        c = getc(cur);
        if (c != EOF)
            return c;
        if (cur != stdin)
            fclose(cur);
        cur = NULL;
    }
}

static void put_line(int fmt, const unsigned char *b, int n, long long addr)
{
    unsigned char w[17] = { 0 };

    memcpy(w, b, (size_t) n);
    if (fmt == F_CANON) {
        printf("%08llx ", addr);
        for (int i = 0; i < 16; i++) {
            if (i == 8)
                putchar(' ');
            if (i < n)
                printf(" %02x", b[i]);
            else
                fputs("   ", stdout);
        }
        fputs("  |", stdout);
        for (int i = 0; i < n; i++)
            putchar(isprint(b[i]) ? b[i] : '.');
        puts("|");
        return;
    }
    printf("%07llx", addr);
    if (fmt == F_OCT1 || fmt == F_CHAR) {
        for (int i = 0; i < 16; i++) {
            if (i >= n) {
                fputs("    ", stdout);
            } else if (fmt == F_OCT1) {
                printf(" %03o", b[i]);
            } else {
                const char *e = NULL;

                switch (b[i]) {
                case '\0': e = "\\0"; break;
                case '\a': e = "\\a"; break;
                case '\b': e = "\\b"; break;
                case '\f': e = "\\f"; break;
                case '\n': e = "\\n"; break;
                case '\r': e = "\\r"; break;
                case '\t': e = "\\t"; break;
                case '\v': e = "\\v"; break;
                }
                if (e != NULL)
                    printf("%4s", e);
                else if (isprint(b[i]))
                    printf("   %c", b[i]);
                else
                    printf(" %03o", b[i]);
            }
        }
        putchar('\n');
        return;
    }
    for (int i = 0; i < 16; i += 2) {
        unsigned v = (unsigned) w[i] | ((unsigned) w[i + 1] << 8);

        switch (fmt) {
        case F_DEFAULT:
            if (i < n) printf(" %04x", v); else fputs("     ", stdout);
            break;
        case F_HEX2:
            if (i < n) printf("    %04x", v); else fputs("        ", stdout);
            break;
        case F_DEC2:
            if (i < n) printf("   %05u", v); else fputs("        ", stdout);
            break;
        case F_OCT2:
            if (i < n) printf("  %06o", v); else fputs("        ", stdout);
            break;
        }
    }
    putchar('\n');
}

int main(int argc, char **argv)
{
    unsigned char buf[16], prev[16];
    long long addr, total = 0;
    int c, have_prev = 0, starred = 0;
    char *stdin_files[] = { "-", NULL };

    while ((c = getopt(argc, argv, "bcCdon:s:vx")) != -1) {
        int f = -1;

        switch (c) {
        case 'b': f = F_OCT1; break;
        case 'c': f = F_CHAR; break;
        case 'C': f = F_CANON; break;
        case 'd': f = F_DEC2; break;
        case 'o': f = F_OCT2; break;
        case 'x': f = F_HEX2; break;
        case 'n': length = number(optarg); break;
        case 's': skip = number(optarg); break;
        case 'v': vflag = 1; break;
        default: usage();
        }
        if (f >= 0 && nfmts < 16)
            fmts[nfmts++] = f;
    }
    if (nfmts == 0)
        fmts[nfmts++] = F_DEFAULT;
    files = argv + optind;
    nfiles = argc - optind;
    if (nfiles == 0) {
        files = stdin_files;
        nfiles = 1;
    }
    for (long long i = 0; i < skip; i++)
        if (next_byte() == EOF)
            break;
    addr = skip;

    for (;;) {
        int n = 0;

        while (n < 16 && (length < 0 || total < length)) {
            int ch = next_byte();

            if (ch == EOF)
                break;
            buf[n++] = (unsigned char) ch;
            total++;
        }
        if (n == 0)
            break;
        if (!vflag && have_prev && n == 16 && memcmp(buf, prev, 16) == 0) {
            if (!starred)
                puts("*");
            starred = 1;
        } else {
            for (int i = 0; i < nfmts; i++)
                put_line(fmts[i], buf, n, addr);
            starred = 0;
        }
        memcpy(prev, buf, (size_t) n);
        have_prev = n == 16;
        addr += n;
        if (n < 16)
            break;
    }
    if (addr > skip || total > 0)
        printf(fmts[nfmts - 1] == F_CANON ? "%08llx\n" : "%07llx\n", addr);
    if (fflush(stdout) != 0)
        return 1;
    return status;
}
