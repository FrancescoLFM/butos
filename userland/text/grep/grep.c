/*
 * grep - search files for lines matching patterns (POSIX, plus the common
 * GNU options -o -w -r -R -H -A -B -C --color).
 *
 * Patterns are basic (-G, default), extended (-E) regular expressions or
 * fixed strings (-F). Invoked as egrep or fgrep it defaults to -E or -F.
 * Exit status: 0 a line was selected, 1 none, 2 error (0 with -q if a line
 * was selected despite errors).
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

struct pattern {
    char *str;
    size_t len;
    regex_t re;
};

static struct pattern *pats;
static size_t npats, cappats;
static int have_patterns;

static int mode = 'G';
static int iflag, vflag, cflag, lflag, Lflag, nflag, qflag, sflag, oflag, wflag, xflag;
static int rflag;               /* 1: -r, 2: -R (follow every symlink) */
static int with_name = -1;      /* -1: decide from the operands */
static long after_ctx = -1, before_ctx = -1;
static int color;
static int status = 1, error;

static const char *progname = "grep";

/* Context state of the current file */
static char **ring;             /* last before_ctx lines */
static size_t *ring_len;
static long ring_cnt, ring_head;
static long after_left;
static long last_out;           /* number of the last printed line, 0 none */
static int printed_any;         /* something printed: separator "--" needed */

static void usage(void)
{
    fprintf(stderr, "usage: %s [-EFGHchilLnoqrRsvwx] [-A n] [-B n] [-C n] [-e pattern]... [-f file]... [pattern] [file...]\n",
            progname);
    exit(2);
}

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", progname);
        exit(2);
    }
    return p;
}

static void add_one(const char *s, size_t len)
{
    if (npats == cappats) {
        cappats = cappats ? cappats * 2 : 8;
        pats = realloc(pats, cappats * sizeof(*pats));
        if (pats == NULL) {
            fprintf(stderr, "%s: out of memory\n", progname);
            exit(2);
        }
    }
    pats[npats].str = xmalloc(len + 1);
    memcpy(pats[npats].str, s, len);
    pats[npats].str[len] = '\0';
    pats[npats].len = len;
    npats++;
}

/* A pattern operand may hold several newline-separated patterns */
static void add_patterns(const char *s)
{
    const char *nl;

    have_patterns = 1;
    while ((nl = strchr(s, '\n')) != NULL) {
        add_one(s, (size_t) (nl - s));
        s = nl + 1;
    }
    add_one(s, strlen(s));
}

static void add_pattern_file(const char *path)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    if (f == NULL) {
        fprintf(stderr, "%s: %s: %s\n", progname, path, strerror(errno));
        exit(2);
    }
    have_patterns = 1;
    while ((n = getline(&line, &cap, f)) > 0) {
        if (line[n - 1] == '\n')
            n--;
        add_one(line, (size_t) n);
    }
    free(line);
    if (f != stdin)
        fclose(f);
}

static void compile_patterns(void)
{
    int cflags = (mode == 'E' ? REG_EXTENDED : 0) | (iflag ? REG_ICASE : 0);

    if (mode == 'F')
        return;
    for (size_t i = 0; i < npats; i++) {
        int rc;

        if (pats[i].len == 0)
            continue;
        rc = regcomp(&pats[i].re, pats[i].str, cflags);
        if (rc != 0) {
            char msg[128];

            regerror(rc, &pats[i].re, msg, sizeof(msg));
            fprintf(stderr, "%s: %s: %s\n", progname, pats[i].str, msg);
            exit(2);
        }
    }
}

static int is_word(int c)
{
    return c == '_' || isalnum((unsigned char) c);
}

static int word_ok(const char *line, size_t len, size_t so, size_t eo)
{
    return (so == 0 || !is_word(line[so - 1])) && (eo == len || !is_word(line[eo]));
}

/* Case-(in)sensitive search of a fixed string in line[pos..len) */
static int fixed_find(const struct pattern *p, const char *line, size_t len, size_t pos, size_t *so)
{
    if (p->len > len)
        return 0;
    for (size_t i = pos; i + p->len <= len; i++) {
        if (iflag ? strncasecmp(line + i, p->str, p->len) == 0 && memchr(line + i, 0, p->len) == NULL
                  : memcmp(line + i, p->str, p->len) == 0) {
            *so = i;
            return 1;
        }
    }
    return 0;
}

/* Runs a regex on line[from..to) (to is not an end of line if noteol) */
static int re_find(const struct pattern *p, const char *line, size_t from, size_t to, int noteol,
                   size_t *so, size_t *eo)
{
    regmatch_t m;

    m.rm_so = (regoff_t) from;
    m.rm_eo = (regoff_t) to;
    if (regexec(&p->re, line, 1, &m, REG_STARTEND | (from > 0 ? REG_NOTBOL : 0) | (noteol ? REG_NOTEOL : 0)))
        return 0;
    *so = (size_t) m.rm_so;
    *eo = (size_t) m.rm_eo;
    return 1;
}

/* Leftmost match of one pattern at or after pos, honouring -w and -x */
static int pat_match(const struct pattern *p, const char *line, size_t len, size_t pos, size_t *rso, size_t *reo)
{
    size_t so, eo;

    if (p->len == 0) {
        if (xflag && len != 0)
            return 0;
        if (wflag) {
            /* the empty word matches a line that is empty or between non-words */
            for (size_t i = pos; i <= len; i++) {
                if (word_ok(line, len, i, i)) {
                    *rso = *reo = i;
                    return 1;
                }
            }
            return 0;
        }
        *rso = *reo = pos;
        return 1;
    }
    while (pos <= len) {
        if (mode == 'F') {
            if (!fixed_find(p, line, len, pos, &so))
                return 0;
            eo = so + p->len;
        } else if (!re_find(p, line, pos, len, 0, &so, &eo)) {
            return 0;
        }
        if (xflag) {
            if (so == 0 && eo == len) {
                *rso = so;
                *reo = eo;
                return 1;
            }
            return 0;
        }
        if (!wflag || word_ok(line, len, so, eo)) {
            *rso = so;
            *reo = eo;
            return 1;
        }
        /* -w: try shorter matches starting at so */
        if (mode != 'F') {
            for (size_t e = eo; e-- > so + 1;) {
                size_t s2, e2;

                if (re_find(p, line, so, e, 1, &s2, &e2) && s2 == so && word_ok(line, len, s2, e2)) {
                    *rso = s2;
                    *reo = e2;
                    return 1;
                }
            }
        }
        pos = so + 1;
    }
    return 0;
}

/* Leftmost (then longest) match among all patterns */
static int line_match(const char *line, size_t len, size_t pos, size_t *rso, size_t *reo)
{
    int found = 0;

    for (size_t i = 0; i < npats; i++) {
        size_t so, eo;

        if (pat_match(&pats[i], line, len, pos, &so, &eo)) {
            if (!found || so < *rso || (so == *rso && eo > *reo)) {
                *rso = so;
                *reo = eo;
                found = 1;
            }
        }
    }
    return found;
}

static void put_prefix(const char *name, long lineno, int sep)
{
    if (with_name) {
        if (color)
            printf("\033[35m%s\033[36m%c\033[m", name, sep);
        else
            printf("%s%c", name, sep);
    }
    if (nflag) {
        if (color)
            printf("\033[32m%ld\033[36m%c\033[m", lineno, sep);
        else
            printf("%ld%c", lineno, sep);
    }
}

static void put_line(const char *name, long lineno, const char *line, size_t len, int sep, int selected)
{
    if ((before_ctx > 0 || after_ctx > 0) && printed_any && last_out != 0 && lineno > last_out + 1)
        fputs(color ? "\033[36m--\033[m\n" : "--\n", stdout);
    put_prefix(name, lineno, sep);
    if (color && selected && !vflag) {
        size_t pos = 0, so, eo;

        while (pos <= len && line_match(line, len, pos, &so, &eo)) {
            if (eo == so) {
                if (so >= len)
                    break;
                eo = so + 1;
                fwrite(line + pos, 1, eo - pos, stdout);
                pos = eo;
                continue;
            }
            fwrite(line + pos, 1, so - pos, stdout);
            fputs("\033[01;31m", stdout);
            fwrite(line + so, 1, eo - so, stdout);
            fputs("\033[m", stdout);
            pos = eo;
        }
        if (pos < len)
            fwrite(line + pos, 1, len - pos, stdout);
    } else {
        fwrite(line, 1, len, stdout);
    }
    putchar('\n');
    last_out = lineno;
    printed_any = 1;
}

static void ring_push(const char *line, size_t len)
{
    long slot;

    if (before_ctx <= 0)
        return;
    slot = (ring_head + ring_cnt) % before_ctx;
    if (ring_cnt == before_ctx) {
        slot = ring_head;
        ring_head = (ring_head + 1) % before_ctx;
    } else {
        ring_cnt++;
    }
    free(ring[slot]);
    ring[slot] = xmalloc(len + 1);
    memcpy(ring[slot], line, len);
    ring_len[slot] = len;
}

/* Searches one open stream; returns the number of selected lines */
static long grep_stream(FILE *f, const char *name)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    long lineno = 0, count = 0;

    ring_cnt = ring_head = 0;
    after_left = 0;
    last_out = 0;
    while ((n = getline(&line, &cap, f)) >= 0) {
        size_t len = (size_t) n, so, eo;
        int selected;

        if (len > 0 && line[len - 1] == '\n')
            len--;
        lineno++;
        selected = line_match(line, len, 0, &so, &eo) != vflag;
        if (!selected) {
            if (after_left > 0 && !cflag && !lflag && !Lflag && !qflag && !oflag) {
                put_line(name, lineno, line, len, '-', 0);
                after_left--;
            } else {
                ring_push(line, len);
            }
            continue;
        }
        count++;
        status = 0;
        if (qflag) {
            free(line);
            exit(0);
        }
        if (lflag || Lflag)
            break;
        if (cflag)
            continue;
        if (oflag) {
            size_t pos = 0;

            if (vflag)
                continue;
            while (pos <= len && line_match(line, len, pos, &so, &eo)) {
                if (eo == so) {
                    pos = so + 1;
                    continue;
                }
                put_prefix(name, lineno, ':');
                if (color)
                    fputs("\033[01;31m", stdout);
                fwrite(line + so, 1, eo - so, stdout);
                fputs(color ? "\033[m\n" : "\n", stdout);
                pos = eo;
            }
            continue;
        }
        /* before context */
        for (long i = 0; i < ring_cnt; i++) {
            long slot = (ring_head + i) % before_ctx;

            put_line(name, lineno - ring_cnt + i, ring[slot], ring_len[slot], '-', 0);
        }
        ring_cnt = ring_head = 0;
        put_line(name, lineno, line, len, ':', 1);
        after_left = after_ctx > 0 ? after_ctx : 0;
    }
    free(line);
    if (ferror(f)) {
        if (!sflag)
            fprintf(stderr, "%s: %s: read error\n", progname, name);
        error = 1;
    }
    if (cflag) {
        if (with_name)
            printf("%s:", name);
        printf("%ld\n", count);
    }
    if (lflag && count > 0)
        printf("%s\n", name);
    if (Lflag && count == 0)
        printf("%s\n", name);
    return count;
}

static void grep_path(const char *path, const char *shown, int top);

static void grep_dir(const char *path, const char *shown)
{
    DIR *d = opendir(path);
    struct dirent *de;
    char **names = NULL;
    size_t n = 0, cap = 0;

    if (d == NULL) {
        if (!sflag)
            fprintf(stderr, "%s: %s: %s\n", progname, shown, strerror(errno));
        error = 1;
        return;
    }
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            names = realloc(names, cap * sizeof(*names));
            if (names == NULL) {
                fprintf(stderr, "%s: out of memory\n", progname);
                exit(2);
            }
        }
        names[n++] = strdup(de->d_name);
    }
    closedir(d);
    for (size_t i = 0; i < n; i++) {
        size_t plen = strlen(path), slen = strlen(shown);
        char *child = xmalloc(plen + strlen(names[i]) + 2);
        char *cshown = xmalloc(slen + strlen(names[i]) + 2);

        sprintf(child, "%s%s%s", path, plen && path[plen - 1] == '/' ? "" : "/", names[i]);
        if (slen == 0)
            strcpy(cshown, names[i]);
        else
            sprintf(cshown, "%s%s%s", shown, shown[slen - 1] == '/' ? "" : "/", names[i]);
        grep_path(child, cshown, 0);
        free(child);
        free(cshown);
        free(names[i]);
    }
    free(names);
}

static void grep_path(const char *path, const char *shown, int top)
{
    struct stat st;
    FILE *f;

    if (strcmp(path, "-") == 0 && top) {
        grep_stream(stdin, "(standard input)");
        return;
    }
    if (rflag) {
        int rc = (rflag == 2 || top) ? stat(path, &st) : lstat(path, &st);

        if (rc == 0 && S_ISLNK(st.st_mode))
            return;     /* -r skips symlinks found while recursing */
        if (rc == 0 && S_ISDIR(st.st_mode)) {
            grep_dir(path, shown);
            return;
        }
    } else if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        if (!sflag)
            fprintf(stderr, "%s: %s: Is a directory\n", progname, shown);
        error = 1;
        return;
    }
    f = fopen(path, "r");
    if (f == NULL) {
        if (!sflag)
            fprintf(stderr, "%s: %s: %s\n", progname, shown, strerror(errno));
        error = 1;
        return;
    }
    grep_stream(f, shown);
    fclose(f);
}

static long parse_num(const char *s)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || v < 0) {
        fprintf(stderr, "%s: %s: invalid context length argument\n", progname, s);
        exit(2);
    }
    return v;
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "color", optional_argument, NULL, 'Z' },
        { "colour", optional_argument, NULL, 'Z' },
        { "help", no_argument, NULL, 'y' },
        { NULL, 0, NULL, 0 },
    };
    const char *base = strrchr(argv[0], '/');
    int c, nfiles;

    base = base ? base + 1 : argv[0];
    if (strcmp(base, "egrep") == 0)
        mode = 'E';
    else if (strcmp(base, "fgrep") == 0)
        mode = 'F';
    progname = base;

    while ((c = getopt_long(argc, argv, "0123456789A:B:C:EFGHLRce:f:hilnoqrsvwx", longopts, NULL)) != -1) {
        switch (c) {
        case 'E': case 'F': case 'G': mode = c; break;
        case 'A': after_ctx = parse_num(optarg); break;
        case 'B': before_ctx = parse_num(optarg); break;
        case 'C': after_ctx = before_ctx = parse_num(optarg); break;
        case 'H': with_name = 1; break;
        case 'h': with_name = 0; break;
        case 'L': Lflag = 1; lflag = 0; break;
        case 'l': lflag = 1; Lflag = 0; break;
        case 'R': rflag = 2; break;
        case 'r': rflag = 1; break;
        case 'c': cflag = 1; break;
        case 'e': add_patterns(optarg); break;
        case 'f': add_pattern_file(optarg); break;
        case 'i': iflag = 1; break;
        case 'n': nflag = 1; break;
        case 'o': oflag = 1; break;
        case 'q': qflag = 1; break;
        case 's': sflag = 1; break;
        case 'v': vflag = 1; break;
        case 'w': wflag = 1; break;
        case 'x': xflag = 1; break;
        case 'Z':
            if (optarg == NULL || strcmp(optarg, "always") == 0 || strcmp(optarg, "yes") == 0)
                color = 1;
            else if (strcmp(optarg, "auto") == 0 || strcmp(optarg, "tty") == 0)
                color = isatty(1);
            else if (strcmp(optarg, "never") == 0 || strcmp(optarg, "no") == 0)
                color = 0;
            else
                usage();
            break;
        default:
            if (c >= '0' && c <= '9') {
                /* -NUM is -C NUM */
                after_ctx = before_ctx = (after_ctx > 0 && after_ctx == before_ctx ? after_ctx * 10 : 0) + (c - '0');
                break;
            }
            usage();
        }
    }
    if (!have_patterns) {
        if (optind >= argc)
            usage();
        add_patterns(argv[optind++]);
    }
    compile_patterns();
    if (before_ctx > 0) {
        ring = calloc((size_t) before_ctx, sizeof(*ring));
        ring_len = calloc((size_t) before_ctx, sizeof(*ring_len));
        if (ring == NULL || ring_len == NULL) {
            fprintf(stderr, "%s: out of memory\n", progname);
            return 2;
        }
    }

    nfiles = argc - optind;
    if (with_name < 0)
        with_name = nfiles > 1 || (rflag && nfiles != 0) || (rflag && nfiles == 0);
    if (nfiles == 0) {
        if (rflag)
            grep_dir(".", "");
        else
            grep_stream(stdin, "(standard input)");
    } else {
        for (int i = optind; i < argc; i++)
            grep_path(argv[i], argv[i], 1);
    }
    fflush(stdout);
    if (error && !(qflag && status == 0))
        return 2;
    return status;
}
