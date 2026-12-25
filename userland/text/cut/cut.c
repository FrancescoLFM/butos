/*
 * cut - select bytes, characters or fields from each line (POSIX, plus
 * --complement and --output-delimiter from GNU). Characters are bytes.
 */
#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *sel;      /* sel[i] != 0: position i (1-based) selected */
static size_t nsel;             /* positions covered by sel */
static size_t open_from;        /* "N-": every position >= open_from (0: none) */
static int mode;                /* 'b', 'c' or 'f' */
static int delim = '\t';
static int sflag, complement;
static const char *outdelim;

static void usage(void)
{
    fprintf(stderr, "usage: cut -b list [-n] [file...]\n"
                    "       cut -c list [file...]\n"
                    "       cut -f list [-d delim] [-s] [file...]\n");
    exit(1);
}

static void bad_list(const char *msg)
{
    fprintf(stderr, "cut: %s\n", msg);
    exit(1);
}

static void mark(size_t from, size_t to)
{
    if (to + 1 > nsel) {
        sel = realloc(sel, to + 1);
        if (sel == NULL)
            bad_list("out of memory");
        memset(sel + nsel, 0, to + 1 - nsel);
        nsel = to + 1;
    }
    for (size_t i = from; i <= to; i++)
        sel[i] = 1;
}

static size_t num(const char **pp)
{
    size_t v = 0;
    const char *p = *pp;

    while (isdigit((unsigned char) *p)) {
        v = v * 10 + (size_t) (*p++ - '0');
        if (v > 10000000)
            bad_list("byte/character/field position too large");
    }
    *pp = p;
    return v;
}

static void parse_list(const char *list)
{
    const char *p = list;

    if (*p == '\0')
        bad_list("list is empty");
    while (*p) {
        size_t from = 1, to;

        if (*p == '-') {
            p++;
            if (!isdigit((unsigned char) *p))
                bad_list("invalid range with no endpoint: -");
            to = num(&p);
            if (to == 0)
                bad_list("fields and positions are numbered from 1");
            mark(1, to);
        } else if (isdigit((unsigned char) *p)) {
            from = num(&p);
            if (from == 0)
                bad_list("fields and positions are numbered from 1");
            if (*p == '-') {
                p++;
                if (isdigit((unsigned char) *p)) {
                    to = num(&p);
                    if (to < from)
                        bad_list("invalid decreasing range");
                    mark(from, to);
                } else if (open_from == 0 || from < open_from) {
                    open_from = from;
                }
            } else {
                mark(from, from);
            }
        } else {
            fprintf(stderr, "cut: invalid byte, character or field list: %s\n", list);
            exit(1);
        }
        if (*p == ',' || *p == ' ' || *p == '\t')
            p++;
        else if (*p != '\0')
            bad_list("invalid byte, character or field list");
    }
}

static int selected(size_t i)
{
    int s = (i < nsel && sel[i]) || (open_from != 0 && i >= open_from);

    return s != complement;
}

static void cut_line(const char *s, size_t len)
{
    if (mode != 'f') {
        int any = 0;
        size_t last = 0;

        for (size_t i = 0; i < len; i++) {
            if (selected(i + 1)) {
                if (outdelim != NULL && any && last != i)
                    fputs(outdelim, stdout);
                putchar(s[i]);
                any = 1;
                last = i + 1;
            }
        }
        putchar('\n');
        return;
    }
    if (memchr(s, delim, len) == NULL) {
        if (!sflag) {
            fwrite(s, 1, len, stdout);
            putchar('\n');
        }
        return;
    }
    {
        size_t field = 1, start = 0;
        int any = 0;

        for (size_t i = 0; i <= len; i++) {
            if (i == len || (unsigned char) s[i] == delim) {
                if (selected(field)) {
                    if (any) {
                        if (outdelim != NULL)
                            fputs(outdelim, stdout);
                        else
                            putchar(delim);
                    }
                    fwrite(s + start, 1, i - start, stdout);
                    any = 1;
                }
                field++;
                start = i + 1;
            }
        }
        putchar('\n');
    }
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "complement", no_argument, NULL, 'C' },
        { "output-delimiter", required_argument, NULL, 'O' },
        { NULL, 0, NULL, 0 },
    };
    const char *list = NULL;
    int c, status = 0;

    while ((c = getopt_long(argc, argv, "b:c:f:d:sn", longopts, NULL)) != -1) {
        switch (c) {
        case 'b': case 'c': case 'f':
            if (mode != 0)
                bad_list("only one type of list may be specified");
            mode = c;
            list = optarg;
            break;
        case 'd':
            if (strlen(optarg) > 1)
                bad_list("the delimiter must be a single character");
            delim = (unsigned char) optarg[0];
            break;
        case 's': sflag = 1; break;
        case 'n': break;
        case 'C': complement = 1; break;
        case 'O': outdelim = optarg; break;
        default: usage();
        }
    }
    if (mode == 0) {
        fprintf(stderr, "cut: you must specify a list of bytes, characters, or fields\n");
        usage();
    }
    if (mode != 'f' && sflag)
        bad_list("suppressing non-delimited lines makes sense only when operating on fields");
    parse_list(list);

    for (int i = optind; i < argc || i == optind; i++) {
        const char *name = i < argc ? argv[i] : "-";
        FILE *f = strcmp(name, "-") == 0 ? stdin : fopen(name, "r");
        char *line = NULL;
        size_t cap = 0;
        ssize_t n;

        if (f == NULL) {
            fprintf(stderr, "cut: %s: %s\n", name, strerror(errno));
            status = 1;
            continue;
        }
        while ((n = getline(&line, &cap, f)) >= 0) {
            size_t len = (size_t) n;

            if (len > 0 && line[len - 1] == '\n')
                len--;
            cut_line(line, len);
        }
        free(line);
        if (f != stdin)
            fclose(f);
        if (i >= argc)
            break;
    }
    if (fflush(stdout) != 0)
        status = 1;
    return status;
}
