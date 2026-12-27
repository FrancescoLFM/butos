/*
 * sed - stream editor (POSIX, plus the usual GNU extensions: -E/-r, -i,
 * -s, -z, one-liner a/i/c text, addresses 0,/re/ addr,+N addr,~N
 * first~step, /re/I, s flags I and M, \U \L \u \l \E in replacements,
 * commands T F z R W Q).
 *
 * The script is compiled into an array of commands; { stores the index of
 * its }, branches the index of their label. Input lines are read one ahead
 * so that $ is known. Without -s/-i all files form one stream.
 */
#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <regex.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- generic helpers ---- */

struct buf {
    char *s;
    size_t len, cap;
};

static void die(const char *fmt, ...)
{
    va_list ap;

    fflush(stdout);
    fputs("sed: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL)
        die("out of memory");
    return p;
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL)
        die("out of memory");
    return p;
}

static char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);

    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static void buf_reserve(struct buf *b, size_t extra)
{
    if (b->len + extra + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 64;

        while (b->len + extra + 1 > cap)
            cap *= 2;
        b->s = xrealloc(b->s, cap);
        b->cap = cap;
    }
}

static void buf_add(struct buf *b, const char *s, size_t n)
{
    buf_reserve(b, n);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void buf_addc(struct buf *b, int c)
{
    char ch = (char) c;

    buf_add(b, &ch, 1);
}

static void buf_set(struct buf *b, const char *s, size_t n)
{
    b->len = 0;
    buf_add(b, s, n);
}

/* ---- compiled script ---- */

enum { A_NONE, A_LINE, A_LAST, A_RE, A_STEP, A_PLUS, A_TILDE, A_ZERO };

struct addr {
    int type;
    long n1, n2;
    regex_t *re;        /* NULL with A_RE: the last regex used */
};

enum { R_LIT, R_GROUP, R_CASE };

struct rpart {
    int type;
    char *s;
    size_t len;
    int n;              /* group number or case operator (U L u l E) */
};

struct wfile {
    char *name;
    FILE *fp;
    struct wfile *next;
};

struct rfile {
    char *name;
    FILE *fp;
    int eof;
    struct rfile *next;
};

struct cmd {
    struct addr a1, a2;
    int naddr, neg;
    int active;
    long range_end;
    char c;
    char *text;         /* a i c text, label, r file name */
    size_t textlen;
    int target;         /* { -> index of }, b t T -> command index (-1 end) */
    /* s */
    regex_t *re;
    struct rpart *parts;
    int nparts, gflag, pflag, occ;
    struct wfile *wf;   /* s///w and w W */
    struct rfile *rf;   /* R */
    unsigned char *ymap;
    int code;           /* q Q exit code, l width (-1 default) */
};

static struct cmd *cmds;
static int ncmds, capcmds;

static struct wfile *wfiles;
static struct rfile *rfiles;

/* script text being compiled */
static const char *script;
static size_t spos, slen;

/* options */
static int nflag, ere, separate, inplace, zflag, unbuffered;
static const char *suffix;
static int lwidth = 70;
static int cflags_extra;

/* ---- script parsing ---- */

static void perr(const char *msg)
{
    die("-e expression #1, char %zu: %s", spos, msg);
}

static int peek(void)
{
    return spos < slen ? (unsigned char) script[spos] : EOF;
}

static int next(void)
{
    return spos < slen ? (unsigned char) script[spos++] : EOF;
}

static void skip_ws(void)
{
    while (peek() == ' ' || peek() == '\t')
        spos++;
}

static struct cmd *new_cmd(void)
{
    if (ncmds == capcmds) {
        capcmds = capcmds ? capcmds * 2 : 32;
        cmds = xrealloc(cmds, (size_t) capcmds * sizeof(*cmds));
    }
    memset(&cmds[ncmds], 0, sizeof(cmds[ncmds]));
    cmds[ncmds].target = -1;
    cmds[ncmds].code = -1;
    return &cmds[ncmds++];
}

/* Reads delimited text up to an unescaped delim; keeps the escapes */
static char *read_delimited(int delim, size_t *len, int is_regex)
{
    struct buf b = { 0 };

    for (;;) {
        int c = next();

        if (c == EOF)
            return NULL;
        if (c == delim)
            break;
        if (c == '\\') {
            int d = next();

            if (d == EOF)
                return NULL;
            if (d == delim && delim != '\n') {
                buf_addc(&b, delim);    /* \delim is the literal delimiter */
            } else if (d == 'n' && is_regex) {
                buf_addc(&b, '\n');
            } else if (d == 't' && is_regex) {
                buf_addc(&b, '\t');
            } else if (d == '\n' && is_regex) {
                buf_addc(&b, '\n');
            } else {
                buf_addc(&b, '\\');
                buf_addc(&b, d);
            }
            continue;
        }
        if (c == '\n' && is_regex)
            perr("unterminated address regex");
        buf_addc(&b, c);
    }
    if (b.s == NULL)
        buf_add(&b, "", 0);
    *len = b.len;
    return b.s;
}

static regex_t *compile_re(const char *src, int flags)
{
    regex_t *re;
    int rc;

    if (*src == '\0')
        return NULL;    /* empty regex: the last one used */
    re = xmalloc(sizeof(*re));
    rc = regcomp(re, src, flags | (ere ? REG_EXTENDED : 0) | cflags_extra);
    if (rc != 0) {
        char msg[128];

        regerror(rc, re, msg, sizeof(msg));
        die("-e expression #1, char %zu: %s", spos, msg);
    }
    return re;
}

static int read_regex_flags(void)
{
    int flags = 0;

    for (;;) {
        int c = peek();

        if (c == 'I') {
            flags |= REG_ICASE;
        } else if (c == 'M') {
            flags |= REG_NEWLINE;
        } else {
            return flags;
        }
        spos++;
    }
}

static long read_num(void)
{
    long n = 0;

    if (!isdigit(peek()))
        perr("expected a number");
    while (isdigit(peek())) {
        n = n * 10 + (next() - '0');
        if (n > LONG_MAX / 20)
            perr("number too large");
    }
    return n;
}

static int parse_addr(struct addr *a, int second)
{
    int c = peek();

    a->type = A_NONE;
    if (isdigit(c)) {
        a->n1 = read_num();
        a->type = A_LINE;
        if (peek() == '~' && !second) {
            spos++;
            a->n2 = isdigit(peek()) ? read_num() : 0;
            a->type = A_STEP;
        } else if (a->n1 == 0 && !second) {
            a->type = A_ZERO;
        }
    } else if (c == '$') {
        spos++;
        a->type = A_LAST;
    } else if (c == '/' || c == '\\') {
        int delim = '/';
        size_t len;
        char *src;

        spos++;
        if (c == '\\') {
            delim = next();
            if (delim == EOF || delim == '\n' || delim == '\\')
                perr("unexpected end of address");
        }
        src = read_delimited(delim, &len, 1);
        if (src == NULL)
            perr("unterminated address regex");
        a->type = A_RE;
        a->re = compile_re(src, read_regex_flags());
        free(src);
    } else if (second && (c == '+' || c == '~')) {
        spos++;
        a->n1 = read_num();
        a->type = c == '+' ? A_PLUS : A_TILDE;
    }
    return a->type != A_NONE;
}

/* After a command: blanks, then ; newline } # or the end */
static void end_cmd(void)
{
    skip_ws();
    if (peek() == ';' || peek() == '\n') {
        spos++;
        return;
    }
    if (peek() == '}' || peek() == '#' || peek() == EOF)
        return;
    perr("extra characters after command");
}

static char *read_label(void)
{
    size_t start;

    skip_ws();
    start = spos;
    while (peek() != EOF && peek() != '\n' && peek() != ';' && peek() != ' ' && peek() != '\t' &&
           peek() != '}')
        spos++;
    return xstrndup(script + start, spos - start);
}

static char *read_filename(void)
{
    size_t start;

    skip_ws();
    start = spos;
    while (peek() != EOF && peek() != '\n')
        spos++;
    if (peek() == '\n')
        spos++;
    return xstrndup(script + start, (size_t) ((spos > start && script[spos - 1] == '\n') ? spos - 1 - start
                                                                                        : spos - start));
}

static struct wfile *get_wfile(const char *name)
{
    struct wfile *w;

    for (w = wfiles; w != NULL; w = w->next)
        if (strcmp(w->name, name) == 0)
            return w;
    w = xmalloc(sizeof(*w));
    w->name = xstrndup(name, strlen(name));
    if (strcmp(name, "/dev/stdout") == 0)
        w->fp = stdout;
    else if (strcmp(name, "/dev/stderr") == 0)
        w->fp = stderr;
    else if ((w->fp = fopen(name, "w")) == NULL)
        die("couldn't open file %s: %s", name, strerror(errno));
    w->next = wfiles;
    wfiles = w;
    return w;
}

static struct rfile *get_rfile(const char *name)
{
    struct rfile *r;

    for (r = rfiles; r != NULL; r = r->next)
        if (strcmp(r->name, name) == 0)
            return r;
    r = xmalloc(sizeof(*r));
    r->name = xstrndup(name, strlen(name));
    r->fp = NULL;
    r->eof = 0;
    r->next = rfiles;
    rfiles = r;
    return r;
}

/* Text of a, i, c: one-liner (GNU) or the POSIX a\<newline>text form */
static void read_text(struct cmd *cmd)
{
    struct buf b = { 0 };

    skip_ws();
    if (peek() == '\\') {
        spos++;
        if (peek() == '\n')
            spos++;
    } else if (peek() == EOF || peek() == '\n') {
        perr("expected \\ after `a', `c' or `i'");
    }
    for (;;) {
        int c = next();

        if (c == EOF || c == '\n')
            break;
        if (c == '\\') {
            c = next();
            if (c == EOF)
                break;
        }
        buf_addc(&b, c);
    }
    buf_addc(&b, '\n');
    cmd->text = b.s;
    cmd->textlen = b.len;
}

static void parse_replacement(struct cmd *cmd, int delim)
{
    struct buf lit = { 0 };
    int cap = 8;

    cmd->parts = xmalloc((size_t) cap * sizeof(*cmd->parts));
    cmd->nparts = 0;
#define FLUSH_LIT() do { \
        if (lit.len) { \
            if (cmd->nparts == cap) { cap *= 2; cmd->parts = xrealloc(cmd->parts, (size_t) cap * sizeof(*cmd->parts)); } \
            cmd->parts[cmd->nparts++] = (struct rpart){ R_LIT, lit.s, lit.len, 0 }; \
            lit.s = NULL; lit.len = lit.cap = 0; \
        } } while (0)
#define ADD_PART(t, num) do { \
        FLUSH_LIT(); \
        if (cmd->nparts == cap) { cap *= 2; cmd->parts = xrealloc(cmd->parts, (size_t) cap * sizeof(*cmd->parts)); } \
        cmd->parts[cmd->nparts++] = (struct rpart){ t, NULL, 0, num }; } while (0)

    for (;;) {
        int c = next();

        if (c == EOF)
            perr("unterminated `s' command");
        if (c == delim)
            break;
        if (c == '&') {
            ADD_PART(R_GROUP, 0);
            continue;
        }
        if (c == '\\') {
            c = next();
            if (c == EOF)
                perr("unterminated `s' command");
            if (c >= '0' && c <= '9') {
                ADD_PART(R_GROUP, c - '0');
            } else if (c == 'n') {
                buf_addc(&lit, '\n');
            } else if (c == 't') {
                buf_addc(&lit, '\t');
            } else if (c == 'U' || c == 'L' || c == 'u' || c == 'l' || c == 'E') {
                ADD_PART(R_CASE, c);
            } else {
                buf_addc(&lit, c);  /* \& \\ \delim \newline */
            }
            continue;
        }
        buf_addc(&lit, c);
    }
    FLUSH_LIT();
#undef FLUSH_LIT
#undef ADD_PART
}

static void parse_s(struct cmd *cmd)
{
    int delim = next(), rflags = 0;
    size_t len;
    char *src;

    if (delim == EOF || delim == '\n' || delim == '\\')
        perr("unterminated `s' command");
    src = read_delimited(delim, &len, 1);
    if (src == NULL)
        perr("unterminated `s' command");
    parse_replacement(cmd, delim);
    cmd->occ = 1;
    for (;;) {
        int c = peek();

        if (c == 'g') {
            cmd->gflag = 1;
        } else if (c == 'p') {
            cmd->pflag = 1;
        } else if (c == 'i' || c == 'I') {
            rflags |= REG_ICASE;
        } else if (c == 'm' || c == 'M') {
            rflags |= REG_NEWLINE;
        } else if (isdigit(c)) {
            cmd->occ = (int) read_num();
            if (cmd->occ == 0)
                perr("number option to `s' command may not be zero");
            continue;
        } else if (c == 'w') {
            char *name;

            spos++;
            name = read_filename();
            cmd->wf = get_wfile(name);
            free(name);
            cmd->re = compile_re(src, rflags);
            free(src);
            return;
        } else {
            break;
        }
        spos++;
    }
    cmd->re = compile_re(src, rflags);
    free(src);
    end_cmd();
}

/* y/abc/xyz/: \\, \n and \delim are the only escapes */
static char *read_y_part(int delim, size_t *len)
{
    struct buf b = { 0 };

    for (;;) {
        int c = next();

        if (c == EOF)
            perr("unterminated `y' command");
        if (c == delim)
            break;
        if (c == '\\') {
            c = next();
            if (c == 'n')
                c = '\n';
            else if (c == 't')
                c = '\t';
            else if (c == 'r')
                c = '\r';
            else if (c != delim && c != '\\' && c != '\n')
                perr("unknown option to `y'");
        }
        buf_addc(&b, c);
    }
    if (b.s == NULL)
        buf_add(&b, "", 0);
    *len = b.len;
    return b.s;
}

static void parse_y(struct cmd *cmd)
{
    int delim = next();
    size_t l1, l2;
    char *s1, *s2;

    if (delim == EOF || delim == '\n' || delim == '\\')
        perr("unterminated `y' command");
    s1 = read_y_part(delim, &l1);
    s2 = read_y_part(delim, &l2);
    if (l1 != l2)
        perr("strings for `y' command are different lengths");
    cmd->ymap = xmalloc(256);
    for (int i = 0; i < 256; i++)
        cmd->ymap[i] = (unsigned char) i;
    for (size_t i = 0; i < l1; i++)
        cmd->ymap[(unsigned char) s1[i]] = (unsigned char) s2[i];
    free(s1);
    free(s2);
    end_cmd();
}

static void parse_script(void)
{
    int *stack = NULL, depth = 0, cap = 0;

    spos = 0;
    for (;;) {
        struct cmd *cmd;
        int c;

        /* blanks, empty commands and comments */
        for (;;) {
            c = peek();
            if (c == ' ' || c == '\t' || c == '\n' || c == ';') {
                spos++;
            } else if (c == '#') {
                while (peek() != EOF && peek() != '\n')
                    spos++;
            } else {
                break;
            }
        }
        if (c == EOF)
            break;

        cmd = new_cmd();
        if (parse_addr(&cmd->a1, 0)) {
            cmd->naddr = 1;
            skip_ws();
            if (peek() == ',') {
                spos++;
                skip_ws();
                if (!parse_addr(&cmd->a2, 1))
                    perr("unexpected `,'");
                cmd->naddr = 2;
            }
        }
        if (cmd->a1.type == A_ZERO && (cmd->naddr != 2 || cmd->a2.type != A_RE))
            perr("invalid usage of line address 0");
        skip_ws();
        while (peek() == '!') {
            cmd->neg = 1;
            spos++;
            skip_ws();
        }
        c = next();
        if (c == EOF)
            perr("missing command");
        cmd->c = (char) c;
        switch (c) {
        case '{':
            if (depth == cap) {
                cap = cap ? cap * 2 : 8;
                stack = xrealloc(stack, (size_t) cap * sizeof(*stack));
            }
            stack[depth++] = ncmds - 1;
            break;
        case '}':
            if (cmd->naddr)
                perr("} doesn't want any addresses");
            if (depth == 0)
                perr("unexpected `}'");
            cmds[stack[--depth]].target = ncmds - 1;
            end_cmd();
            break;
        case 'a': case 'i': case 'c':
            read_text(cmd);
            break;
        case ':':
            if (cmd->naddr)
                perr(": doesn't want any addresses");
            cmd->text = read_label();
            if (*cmd->text == '\0')
                perr("\":\" lacks a label");
            end_cmd();
            break;
        case 'b': case 't': case 'T':
            cmd->text = read_label();
            end_cmd();
            break;
        case 'r': case 'w': case 'R': case 'W':
            cmd->text = read_filename();
            if (c == 'w' || c == 'W')
                cmd->wf = get_wfile(cmd->text);
            else if (c == 'R')
                cmd->rf = get_rfile(cmd->text);
            break;
        case 'q': case 'Q': case 'l': case 'L':
            skip_ws();
            if (isdigit(peek()))
                cmd->code = (int) read_num();
            end_cmd();
            break;
        case 's':
            parse_s(cmd);
            break;
        case 'y':
            parse_y(cmd);
            break;
        case '=': case 'd': case 'D': case 'g': case 'G': case 'h': case 'H': case 'n': case 'N':
        case 'p': case 'P': case 'x': case 'z': case 'F':
            end_cmd();
            break;
        default:
            spos--;
            perr("unknown command");
        }
    }
    if (depth != 0)
        perr("unmatched `{'");
    free(stack);

    /* resolve branch targets */
    for (int i = 0; i < ncmds; i++) {
        struct cmd *cmd = &cmds[i];

        if (cmd->c != 'b' && cmd->c != 't' && cmd->c != 'T')
            continue;
        if (*cmd->text == '\0') {
            cmd->target = -1;
            continue;
        }
        cmd->target = -2;
        for (int j = 0; j < ncmds; j++) {
            if (cmds[j].c == ':' && strcmp(cmds[j].text, cmd->text) == 0) {
                cmd->target = j;
                break;
            }
        }
        if (cmd->target == -2)
            die("-e expression #1: can't find label for jump to `%s'", cmd->text);
    }
}

/* ---- input ---- */

static char **files;
static int nfiles, fileidx;
static FILE *infp;
static const char *inname = "-";
static struct buf la;           /* lookahead line */
static int la_valid, la_nl;
static int exit_status;
static char delim_ch = '\n';

static int open_next_file(void)
{
    while (fileidx < nfiles) {
        const char *name = files[fileidx++];

        if (strcmp(name, "-") == 0) {
            infp = stdin;
            inname = "-";
            return 1;
        }
        infp = fopen(name, "r");
        if (infp != NULL) {
            struct stat st;

            if (fstat(fileno(infp), &st) == 0 && S_ISDIR(st.st_mode)) {
                fprintf(stderr, "sed: couldn't edit %s: not a regular file\n", name);
                fclose(infp);
                infp = NULL;
                exit_status = 2;
                continue;
            }
            inname = name;
            return 1;
        }
        fprintf(stderr, "sed: can't read %s: %s\n", name, strerror(errno));
        exit_status = 2;
        if (separate)
            return 0;
    }
    return 0;
}

static void close_input(void)
{
    if (infp != NULL && infp != stdin)
        fclose(infp);
    infp = NULL;
}

/* Fills the lookahead; returns 0 at the end of the input (or of the file
   with -s/-i) */
static int fill_la(void)
{
    static char *line;
    static size_t cap;

    if (la_valid)
        return 1;
    for (;;) {
        ssize_t n;

        if (infp == NULL) {
            if (separate || !open_next_file())
                return 0;
        }
        n = getdelim(&line, &cap, delim_ch, infp);
        if (n > 0) {
            la_nl = line[n - 1] == delim_ch;
            buf_set(&la, line, (size_t) (la_nl ? n - 1 : n));
            la_valid = 1;
            return 1;
        }
        close_input();
        if (separate)
            return 0;
    }
}

/* ---- execution state ---- */

static struct buf ps, hs;       /* pattern and hold space */
static int ps_nl;               /* current line ended with a newline */
static long lineno;
static int tflag;
static int quitting = -1;       /* exit code once q/Q ran */
static FILE *out;
static int out_missing_nl;
static regex_t *last_re;

enum { Q_TEXT, Q_RFILE, Q_LINE };

struct qent {
    int type;
    char *s;
    size_t len;
};

static struct qent *appq;
static int nappq, capappq;

static void ck_write(FILE *fp, const char *s, size_t n)
{
    if (n && fwrite(s, 1, n, fp) != n) {
        fprintf(stderr, "sed: couldn't write: %s\n", strerror(errno));
        exit(4);
    }
}

static void out_begin(FILE *fp)
{
    if (fp == out && out_missing_nl) {
        ck_write(fp, &delim_ch, 1);
        out_missing_nl = 0;
    }
}

/* Writes a line of text; the newline is held back if the input line had
   none, until something else is written */
static void out_line(FILE *fp, const char *s, size_t n, int nl)
{
    out_begin(fp);
    ck_write(fp, s, n);
    if (nl || fp != out)
        ck_write(fp, &delim_ch, 1);
    else
        out_missing_nl = 1;
    if (unbuffered)
        fflush(fp);
}

static void out_text(FILE *fp, const char *s, size_t n)
{
    out_begin(fp);
    ck_write(fp, s, n);
}

static void queue_add(int type, const char *s, size_t len)
{
    if (nappq == capappq) {
        capappq = capappq ? capappq * 2 : 8;
        appq = xrealloc(appq, (size_t) capappq * sizeof(*appq));
    }
    appq[nappq].type = type;
    appq[nappq].s = (char *) s;
    appq[nappq].len = len;
    nappq++;
}

static void flush_appends(void)
{
    for (int i = 0; i < nappq; i++) {
        struct qent *q = &appq[i];

        if (q->type == Q_TEXT) {
            out_text(out, q->s, q->len);
        } else if (q->type == Q_LINE) {
            out_text(out, q->s, q->len);
            free(q->s);
        } else {
            FILE *f = fopen(q->s, "r");
            char tmp[4096];
            size_t n;

            if (f == NULL)
                continue;
            while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0)
                out_text(out, tmp, n);
            fclose(f);
        }
    }
    nappq = 0;
}

static int is_last(void)
{
    return !fill_la();
}

/* Reads the next line into the pattern space (append: N) */
static int read_line(int append)
{
    if (!fill_la())
        return 0;
    if (append) {
        buf_addc(&ps, '\n');
        buf_add(&ps, la.s, la.len);
    } else {
        buf_set(&ps, la.s, la.len);
    }
    ps_nl = la_nl;
    la_valid = 0;
    lineno++;
    tflag = append ? tflag : 0;
    return 1;
}

static regex_t *use_re(regex_t *re)
{
    if (re == NULL) {
        if (last_re == NULL)
            die("no previous regular expression");
        return last_re;
    }
    last_re = re;
    return re;
}

static int re_match(regex_t *re, const char *s, size_t len, size_t from, regmatch_t *m, size_t nm)
{
    regmatch_t tmp[10];

    if (nm == 0) {
        m = tmp;
        nm = 1;
    }
    m[0].rm_so = (regoff_t) from;
    m[0].rm_eo = (regoff_t) len;
    return regexec(use_re(re), s, nm, m, REG_STARTEND | (from > 0 ? REG_NOTBOL : 0)) == 0;
}

static int match1(struct addr *a)
{
    switch (a->type) {
    case A_LINE:
        return lineno == a->n1;
    case A_LAST:
        return is_last();
    case A_STEP:
        if (a->n2 <= 0)
            return lineno == a->n1;
        return lineno >= a->n1 && (lineno - a->n1) % a->n2 == 0;
    case A_RE:
        return re_match(a->re, ps.s ? ps.s : "", ps.len, 0, NULL, 0);
    default:
        return 0;
    }
}

static int match_addr(struct cmd *cmd)
{
    int r;

    if (cmd->naddr == 0)
        return 1;
    if (cmd->naddr == 1)
        return match1(&cmd->a1) != cmd->neg;
    if (!cmd->active && cmd->a1.type == A_ZERO && lineno == 1)
        cmd->active = 1;
    if (!cmd->active) {
        r = match1(&cmd->a1);
        if (r) {
            switch (cmd->a2.type) {
            case A_LINE:
                cmd->active = cmd->a2.n1 > lineno;
                break;
            case A_PLUS:
                cmd->range_end = lineno + cmd->a2.n1;
                cmd->active = cmd->a2.n1 > 0;
                break;
            case A_TILDE:
                cmd->active = cmd->a2.n1 > 0 && lineno % cmd->a2.n1 != 0;
                break;
            case A_LAST:
                cmd->active = !is_last();
                break;
            default:
                cmd->active = 1;
                break;
            }
        }
    } else {
        r = 1;
        switch (cmd->a2.type) {
        case A_LINE:
            if (lineno >= cmd->a2.n1)
                cmd->active = 0;
            break;
        case A_PLUS:
            if (lineno >= cmd->range_end)
                cmd->active = 0;
            break;
        case A_TILDE:
            if (lineno % cmd->a2.n1 == 0)
                cmd->active = 0;
            break;
        case A_LAST:
            if (is_last())
                cmd->active = 0;
            break;
        case A_RE:
            if (match1(&cmd->a2))
                cmd->active = 0;
            break;
        }
    }
    return r != cmd->neg;
}

static void case_add(struct buf *b, const char *s, size_t n, int *mode, int *once)
{
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char) s[i];

        if (*once == 'u') {
            c = toupper(c);
            *once = 0;
        } else if (*once == 'l') {
            c = tolower(c);
            *once = 0;
        } else if (*mode == 'U') {
            c = toupper(c);
        } else if (*mode == 'L') {
            c = tolower(c);
        }
        buf_addc(b, c);
    }
}

static void do_subst(struct cmd *cmd)
{
    regmatch_t m[10];
    struct buf res = { 0 };
    size_t pos = 0, len = ps.len;
    long count = 0;
    int done = 0, any = 0;
    long prev_end = -1;
    const char *s = ps.s ? ps.s : "";

    buf_add(&res, "", 0);
    while (pos <= len && !done) {
        size_t so, eo;

        if (!re_match(cmd->re, s, len, pos, m, 10))
            break;
        so = (size_t) m[0].rm_so;
        eo = (size_t) m[0].rm_eo;
        if (so == eo && (long) so == prev_end) {
            /* no empty match right after the previous match */
            if (so >= len)
                break;
            buf_add(&res, s + pos, so + 1 - pos);
            pos = so + 1;
            continue;
        }
        count++;
        buf_add(&res, s + pos, so - pos);
        if (count >= cmd->occ) {
            int mode = 0, once = 0;

            for (int i = 0; i < cmd->nparts; i++) {
                struct rpart *p = &cmd->parts[i];

                if (p->type == R_LIT) {
                    case_add(&res, p->s, p->len, &mode, &once);
                } else if (p->type == R_GROUP) {
                    if (p->n < 10 && m[p->n].rm_so >= 0)
                        case_add(&res, s + m[p->n].rm_so, (size_t) (m[p->n].rm_eo - m[p->n].rm_so), &mode,
                                 &once);
                } else if (p->n == 'u' || p->n == 'l') {
                    once = p->n;
                } else {
                    mode = p->n == 'E' ? 0 : p->n;
                    once = 0;
                }
            }
            any = 1;
            if (!cmd->gflag)
                done = 1;
        } else {
            buf_add(&res, s + so, eo - so);
        }
        prev_end = (long) eo;
        if (so == eo) {
            if (so < len)
                buf_add(&res, s + so, 1);
            pos = so + 1;
        } else {
            pos = eo;
        }
    }
    if (!any) {
        free(res.s);
        return;
    }
    if (pos < len)
        buf_add(&res, s + pos, len - pos);
    free(ps.s);
    ps = res;
    tflag = 1;
    if (cmd->pflag)
        out_line(out, ps.s, ps.len, ps_nl);
    if (cmd->wf != NULL)
        out_line(cmd->wf->fp, ps.s, ps.len, 1);
}

static void do_list(int width)
{
    struct buf b = { 0 };
    size_t col = 0;
    const char *s = ps.s ? ps.s : "";

    if (width < 0)
        width = lwidth;
    out_begin(out);
    for (size_t i = 0; i < ps.len; i++) {
        unsigned char c = (unsigned char) s[i];
        char esc[8];

        switch (c) {
        case '\\': strcpy(esc, "\\\\"); break;
        case '\a': strcpy(esc, "\\a"); break;
        case '\b': strcpy(esc, "\\b"); break;
        case '\f': strcpy(esc, "\\f"); break;
        case '\n': strcpy(esc, "\\n"); break;
        case '\r': strcpy(esc, "\\r"); break;
        case '\t': strcpy(esc, "\\t"); break;
        case '\v': strcpy(esc, "\\v"); break;
        default:
            if (isprint(c)) {
                esc[0] = (char) c;
                esc[1] = '\0';
            } else {
                sprintf(esc, "\\%03o", c);
            }
        }
        if (width > 1 && col + strlen(esc) > (size_t) width - 1) {
            buf_add(&b, "\\\n", 2);
            col = 0;
        }
        buf_add(&b, esc, strlen(esc));
        col += strlen(esc);
    }
    buf_add(&b, "$\n", 2);
    ck_write(out, b.s, b.len);
    free(b.s);
}

/* Runs the script on the pattern space; returns 0 to end the cycle
   normally, 1 when the pattern space must not be printed (d, D) and 2 when
   D restarts the cycle without reading */
static int execute(void)
{
    int pc = 0;

    while (pc < ncmds) {
        struct cmd *cmd = &cmds[pc];

        if (cmd->c == '}' || cmd->c == ':' || !match_addr(cmd)) {
            if (cmd->c == '{')
                pc = cmd->target;
            pc++;
            continue;
        }
        switch (cmd->c) {
        case '{':
            break;
        case '=':
            out_begin(out);
            fprintf(out, "%ld\n", lineno);
            break;
        case 'a':
            queue_add(Q_TEXT, cmd->text, cmd->textlen);
            break;
        case 'i':
            out_text(out, cmd->text, cmd->textlen);
            break;
        case 'c':
            if (cmd->naddr < 2 || !cmd->active || cmd->neg)
                out_text(out, cmd->text, cmd->textlen);
            return 1;
        case 'b':
            if (cmd->target < 0)
                return 0;
            pc = cmd->target;
            continue;
        case 't':
        case 'T':
            if (tflag == (cmd->c == 't')) {
                tflag = 0;
                if (cmd->target < 0)
                    return 0;
                pc = cmd->target;
                continue;
            }
            tflag = 0;
            break;
        case 'd':
            return 1;
        case 'D': {
            char *nl = ps.len ? memchr(ps.s, '\n', ps.len) : NULL;

            if (nl == NULL)
                return 1;
            ps.len -= (size_t) (nl + 1 - ps.s);
            memmove(ps.s, nl + 1, ps.len);
            ps.s[ps.len] = '\0';
            return 2;
        }
        case 'e':
            break;
        case 'F':
            out_begin(out);
            fprintf(out, "%s\n", inname);
            break;
        case 'g':
            buf_set(&ps, hs.s ? hs.s : "", hs.len);
            break;
        case 'G':
            buf_addc(&ps, '\n');
            buf_add(&ps, hs.s ? hs.s : "", hs.len);
            break;
        case 'h':
            buf_set(&hs, ps.s ? ps.s : "", ps.len);
            break;
        case 'H':
            buf_addc(&hs, '\n');
            buf_add(&hs, ps.s ? ps.s : "", ps.len);
            break;
        case 'x': {
            struct buf t = ps;

            ps = hs;
            hs = t;
            break;
        }
        case 'l':
            do_list(cmd->code);
            break;
        case 'n':
            if (!fill_la()) {
                return 0;   /* no next line: end like the end of the script */
            }
            if (!nflag)
                out_line(out, ps.s ? ps.s : "", ps.len, ps_nl);
            flush_appends();
            read_line(0);
            break;
        case 'N':
            if (!fill_la()) {
                return 0;   /* GNU: print the pattern space and quit */
            }
            flush_appends();
            read_line(1);
            break;
        case 'p':
            out_line(out, ps.s ? ps.s : "", ps.len, ps_nl);
            break;
        case 'P': {
            char *nl = ps.len ? memchr(ps.s, '\n', ps.len) : NULL;

            out_line(out, ps.s ? ps.s : "", nl ? (size_t) (nl - ps.s) : ps.len, 1);
            break;
        }
        case 'q':
            quitting = cmd->code < 0 ? 0 : cmd->code;
            return 0;
        case 'Q':
            quitting = cmd->code < 0 ? 0 : cmd->code;
            return 1;
        case 'r':
            queue_add(Q_RFILE, cmd->text, 0);
            break;
        case 'R': {
            struct rfile *r = cmd->rf;
            char *line = NULL;
            size_t cap = 0;
            ssize_t n;

            if (r->eof)
                break;
            if (r->fp == NULL && (r->fp = fopen(r->name, "r")) == NULL) {
                r->eof = 1;
                break;
            }
            n = getline(&line, &cap, r->fp);
            if (n <= 0) {
                free(line);
                r->eof = 1;
                break;
            }
            if (line[n - 1] != '\n') {
                line = xrealloc(line, (size_t) n + 2);
                line[n++] = '\n';
            }
            queue_add(Q_LINE, line, (size_t) n);
            break;
        }
        case 's':
            do_subst(cmd);
            break;
        case 'w':
            out_line(cmd->wf->fp, ps.s ? ps.s : "", ps.len, 1);
            break;
        case 'W': {
            char *nl = ps.len ? memchr(ps.s, '\n', ps.len) : NULL;

            out_line(cmd->wf->fp, ps.s ? ps.s : "", nl ? (size_t) (nl - ps.s) : ps.len, 1);
            break;
        }
        case 'y':
            for (size_t i = 0; i < ps.len; i++)
                ps.s[i] = (char) cmd->ymap[(unsigned char) ps.s[i]];
            break;
        case 'z':
            ps.len = 0;
            if (ps.s)
                ps.s[0] = '\0';
            break;
        }
        pc++;
    }
    return 0;
}

/* Processes the input until its end (one file with -s/-i) */
static void run_unit(void)
{
    int r = 0;

    lineno = 0;
    for (int i = 0; i < ncmds; i++)
        cmds[i].active = 0;
    for (;;) {
        if (r != 2) {
            if (!read_line(0))
                break;
        }
        r = execute();
        if (r == 0 && !nflag)
            out_line(out, ps.s ? ps.s : "", ps.len, ps_nl);
        flush_appends();
        if (quitting >= 0)
            break;
    }
}

/* -i: runs the script on each file, writing a temporary file renamed over it */
static void run_inplace(void)
{
    for (int i = 0; i < nfiles && quitting < 0; i++) {
        const char *name = files[i];
        char *dir, *tmp, *slash;
        struct stat st;
        int fd;

        infp = fopen(name, "r");
        if (infp == NULL) {
            fprintf(stderr, "sed: can't read %s: %s\n", name, strerror(errno));
            exit_status = 2;
            continue;
        }
        if (fstat(fileno(infp), &st) == 0 && !S_ISREG(st.st_mode)) {
            fprintf(stderr, "sed: couldn't edit %s: not a regular file\n", name);
            fclose(infp);
            infp = NULL;
            exit_status = 4;
            continue;
        }
        inname = name;
        dir = xstrndup(name, strlen(name));
        slash = strrchr(dir, '/');
        if (slash != NULL)
            slash[1] = '\0';
        else
            dir[0] = '\0';
        tmp = xmalloc(strlen(dir) + 16);
        sprintf(tmp, "%ssXXXXXX", dir);   /* 7-character name: fits 8.3 */
        fd = mkstemp(tmp);
        if (fd < 0 || (out = fdopen(fd, "w")) == NULL)
            die("couldn't open temporary file %s: %s", tmp, strerror(errno));
        out_missing_nl = 0;
        la_valid = 0;
        run_unit();
        if (fflush(out) != 0 || fclose(out) != 0)
            die("couldn't write %s: %s", tmp, strerror(errno));
        out = stdout;
        out_missing_nl = 0;
        close_input();
        if (suffix != NULL && *suffix != '\0') {
            char *bak = xmalloc(strlen(name) + strlen(suffix) + 1);

            sprintf(bak, "%s%s", name, suffix);
            if (rename(name, bak) != 0)
                fprintf(stderr, "sed: cannot rename %s: %s\n", name, strerror(errno));
            free(bak);
        }
        chmod(tmp, st.st_mode & 07777);
        if (rename(tmp, name) != 0) {
            fprintf(stderr, "sed: cannot rename %s: %s\n", tmp, strerror(errno));
            unlink(tmp);
            exit_status = 4;
        }
        free(tmp);
        free(dir);
    }
}

static struct buf script_buf;

static void add_script(const char *s, size_t n)
{
    if (script_buf.len)
        buf_addc(&script_buf, '\n');
    buf_add(&script_buf, s, n);
}

static void add_script_file(const char *path)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
    char tmp[4096];
    size_t n;
    struct buf b = { 0 };

    if (f == NULL)
        die("couldn't open file %s: %s", path, strerror(errno));
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0)
        buf_add(&b, tmp, n);
    if (f != stdin)
        fclose(f);
    if (b.len && b.s[b.len - 1] == '\n')
        b.len--;
    add_script(b.s ? b.s : "", b.len);
    free(b.s);
}

static void usage(void)
{
    fprintf(stderr, "usage: sed [-nErsuz] [-i[SUFFIX]] [-l N] script [file...]\n"
                    "       sed [-nErsuz] [-i[SUFFIX]] [-e script]... [-f file]... [file...]\n");
    exit(1);
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "expression", required_argument, NULL, 'e' },
        { "file", required_argument, NULL, 'f' },
        { "in-place", optional_argument, NULL, 'i' },
        { "line-length", required_argument, NULL, 'l' },
        { "quiet", no_argument, NULL, 'n' },
        { "silent", no_argument, NULL, 'n' },
        { "regexp-extended", no_argument, NULL, 'E' },
        { "separate", no_argument, NULL, 's' },
        { "unbuffered", no_argument, NULL, 'u' },
        { "null-data", no_argument, NULL, 'z' },
        { NULL, 0, NULL, 0 },
    };
    int c, have_script = 0;
    char *stdin_files[] = { "-", NULL };

    while ((c = getopt_long(argc, argv, "e:f:i::l:nErsuz", longopts, NULL)) != -1) {
        switch (c) {
        case 'e':
            add_script(optarg, strlen(optarg));
            have_script = 1;
            break;
        case 'f':
            add_script_file(optarg);
            have_script = 1;
            break;
        case 'i':
            inplace = separate = 1;
            suffix = optarg;
            break;
        case 'l':
            lwidth = atoi(optarg);
            break;
        case 'n':
            nflag = 1;
            break;
        case 'E': case 'r':
            ere = 1;
            break;
        case 's':
            separate = 1;
            break;
        case 'u':
            unbuffered = 1;
            break;
        case 'z':
            zflag = 1;
            delim_ch = '\0';
            break;
        default:
            usage();
        }
    }
    if (!have_script) {
        if (optind >= argc)
            usage();
        add_script(argv[optind], strlen(argv[optind]));
        optind++;
    }
    script = script_buf.s ? script_buf.s : "";
    slen = script_buf.len;
    if (slen >= 2 && script[0] == '#' && script[1] == 'n' && (slen == 2 || script[2] == '\n'))
        nflag = 1;
    out = stdout;
    parse_script();

    files = argv + optind;
    nfiles = argc - optind;
    if (nfiles == 0) {
        if (inplace)
            die("no input files");
        files = stdin_files;
        nfiles = 1;
    }
    if (inplace) {
        run_inplace();
    } else if (separate) {
        for (int i = 0; i < nfiles && quitting < 0; i++) {
            fileidx = i;
            if (!open_next_file())
                continue;
            la_valid = 0;
            run_unit();
            close_input();
        }
    } else {
        run_unit();
    }
    if (fflush(stdout) != 0)
        exit(4);
    for (struct wfile *w = wfiles; w != NULL; w = w->next)
        if (w->fp != stdout && w->fp != stderr)
            fclose(w->fp);
    if (quitting > 0)
        return quitting;
    return exit_status;
}
