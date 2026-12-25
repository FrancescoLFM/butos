/*
 * awk - pattern scanning and processing language (POSIX).
 *
 * The program is lexed and parsed by recursive descent into a tree that
 * is evaluated directly. Values are cells holding a number, a reference
 * counted string, or both (numeric strings from input). Arrays are hash
 * tables that iterate in insertion order. Regular expressions are POSIX
 * EREs (regcomp); dynamic ones are cached.
 *
 * Supported: patterns (BEGIN, END, expressions, ranges), all POSIX
 * statements and operators, user functions with local arrays, getline in
 * every form, output redirection to files and pipes, printf/sprintf, the
 * POSIX built-in functions plus fflush, nextfile, delete of a whole array,
 * regex RS (GNU), ENVIRON, -F -v -f.
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <regex.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

/* ---------------------------------------------------------------- utils */

static const char *progname = "awk";
static int lineno = 1;          /* program line, for errors */

static __attribute__((noreturn)) void fatal(const char *fmt, ...)
{
    va_list ap;

    fflush(stdout);
    fprintf(stderr, "%s: ", progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}

static __attribute__((noreturn)) void syntax(const char *msg)
{
    fatal("syntax error at source line %d: %s", lineno, msg);
}

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL)
        fatal("out of memory");
    return p;
}

static void *xcalloc(size_t n, size_t m)
{
    void *p = calloc(n ? n : 1, m ? m : 1);

    if (p == NULL)
        fatal("out of memory");
    return p;
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL)
        fatal("out of memory");
    return p;
}

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = xmalloc(n);

    memcpy(p, s, n);
    return p;
}

/* growable byte buffer */
struct buf {
    char *s;
    size_t len, cap;
};

static void buf_add(struct buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 64;

        while (b->len + n + 1 > cap)
            cap *= 2;
        b->s = xrealloc(b->s, cap);
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void buf_addc(struct buf *b, int c)
{
    char ch = (char) c;

    buf_add(b, &ch, 1);
}

static void buf_adds(struct buf *b, const char *s)
{
    buf_add(b, s, strlen(s));
}

/* ---------------------------------------------------------- strings */

struct str {
    int ref;
    size_t len;
    char s[];
};

static struct str *str_new(const char *s, size_t len)
{
    struct str *p = xmalloc(sizeof(*p) + len + 1);

    p->ref = 1;
    p->len = len;
    memcpy(p->s, s, len);
    p->s[len] = '\0';
    return p;
}

static struct str *str_c(const char *s)
{
    return str_new(s, strlen(s));
}

static struct str *str_ref(struct str *s)
{
    if (s)
        s->ref++;
    return s;
}

static void str_unref(struct str *s)
{
    if (s && --s->ref == 0)
        free(s);
}

static struct str *str_from_buf(struct buf *b)
{
    struct str *s = str_new(b->s ? b->s : "", b->len);

    free(b->s);
    b->s = NULL;
    b->len = b->cap = 0;
    return s;
}

/* ------------------------------------------------------------ cells */

#define C_NUM    1      /* num is valid */
#define C_STR    2      /* s is valid */
#define C_STRNUM 4      /* string from input that looks numeric */
#define C_UNINIT 8      /* never assigned: "" and 0 */

typedef struct cell {
    int flags;
    double num;
    struct str *s;
} cell;

static struct str *empty_str;

static cell mk_num(double d)
{
    cell c = { C_NUM, d, NULL };

    return c;
}

static cell mk_str(struct str *s)      /* takes the reference */
{
    cell c = { C_STR, 0, s };

    return c;
}

static cell mk_uninit(void)
{
    cell c = { C_UNINIT, 0, NULL };

    return c;
}

static void cell_free(cell *c)
{
    str_unref(c->s);
    c->s = NULL;
    c->flags = C_UNINIT;
}

static cell cell_dup(const cell *c)
{
    cell d = *c;

    str_ref(d.s);
    return d;
}

/* Length of the decimal number at s (sign excluded), 0 if none */
static size_t scan_number(const char *s)
{
    const char *p = s;
    int digits = 0;

    while (isdigit((unsigned char) *p)) {
        p++;
        digits++;
    }
    if (*p == '.') {
        p++;
        while (isdigit((unsigned char) *p)) {
            p++;
            digits++;
        }
    }
    if (digits == 0)
        return 0;
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;

        if (*q == '+' || *q == '-')
            q++;
        if (isdigit((unsigned char) *q)) {
            while (isdigit((unsigned char) *q))
                q++;
            p = q;
        }
    }
    return (size_t) (p - s);
}

static int is_blank_ch(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/* Does s look like a number as a whole (POSIX numeric string)? */
static int looks_numeric(const char *s, double *out)
{
    const char *p = s, *start;
    size_t n;

    while (is_blank_ch((unsigned char) *p))
        p++;
    start = p;
    if (*p == '+' || *p == '-')
        p++;
    n = scan_number(p);
    if (n == 0)
        return 0;
    p += n;
    while (is_blank_ch((unsigned char) *p))
        p++;
    if (*p != '\0')
        return 0;
    *out = strtod(start, NULL);
    return 1;
}

/* A string from input: numeric string if it looks like a number */
static cell mk_input(struct str *s)
{
    cell c = mk_str(s);
    double d;

    if (looks_numeric(s->s, &d)) {
        c.flags |= C_STRNUM | C_NUM;
        c.num = d;
    }
    return c;
}

/* Leading numeric prefix of a string, as awk converts strings */
static double str_to_num(const char *s)
{
    const char *p = s;
    char tmp[512];
    size_t n, sign = 0;

    while (is_blank_ch((unsigned char) *p))
        p++;
    if (*p == '+' || *p == '-')
        sign = 1;
    n = scan_number(p + sign);
    if (n == 0)
        return 0;
    n += sign;
    if (n >= sizeof(tmp))
        n = sizeof(tmp) - 1;
    memcpy(tmp, p, n);
    tmp[n] = '\0';
    return strtod(tmp, NULL);
}

static double cell_num(const cell *c)
{
    if (c->flags & C_NUM)
        return c->num;
    if (c->flags & C_UNINIT)
        return 0;
    return str_to_num(c->s->s);
}

static struct str *num_to_str(double d, const char *fmt)
{
    char buf[512];

    if (isnan(d))
        snprintf(buf, sizeof(buf), "%s", signbit(d) ? "-nan" : "nan");
    else if (isinf(d))
        snprintf(buf, sizeof(buf), "%s", d < 0 ? "-inf" : "inf");
    else if (fabs(d) < 1e16 && d == (double) (long long) d)
        snprintf(buf, sizeof(buf), "%lld", (long long) d);
    else if (fabs(d) < 1e30 && d == floor(d))
        snprintf(buf, sizeof(buf), "%.0f", d);
    else if (*fmt && strchr("diouxXc", fmt[strlen(fmt) - 1]))
        snprintf(buf, sizeof(buf), "%lld", (long long) d);   /* integer CONVFMT */
    else
        snprintf(buf, sizeof(buf), fmt, d);
    return str_c(buf);
}

static struct str *var_convfmt(void);

/* String value (new reference), numbers converted with CONVFMT */
static struct str *cell_str(const cell *c)
{
    if (c->flags & C_STR)
        return str_ref(c->s);
    if (c->flags & C_UNINIT)
        return str_ref(empty_str);
    {
        struct str *f = var_convfmt();
        struct str *r = num_to_str(c->num, f->s);

        str_unref(f);
        return r;
    }
}

/* ----------------------------------------------------------- arrays */

struct elem {
    struct str *key;
    unsigned hash;
    cell val;
    struct elem *hnext;         /* hash chain */
    struct elem *prev, *next;   /* insertion order */
};

struct array {
    size_t n, nb;
    struct elem **b;
    struct elem *first, *last;
};

static unsigned hash_str(const char *s, size_t n)
{
    unsigned h = 2166136261u;

    for (size_t i = 0; i < n; i++)
        h = (h ^ (unsigned char) s[i]) * 16777619u;
    return h;
}

static struct array *arr_new(void)
{
    struct array *a = xcalloc(1, sizeof(*a));

    a->nb = 16;
    a->b = xcalloc(a->nb, sizeof(*a->b));
    return a;
}

static struct elem *arr_find(struct array *a, struct str *key, int create)
{
    unsigned h = hash_str(key->s, key->len);
    struct elem *e;

    for (e = a->b[h & (a->nb - 1)]; e != NULL; e = e->hnext)
        if (e->hash == h && e->key->len == key->len && memcmp(e->key->s, key->s, key->len) == 0)
            return e;
    if (!create)
        return NULL;
    if (a->n + 1 > a->nb * 2) {
        size_t nb = a->nb * 4;
        struct elem **nbk = xcalloc(nb, sizeof(*nbk));

        for (struct elem *x = a->first; x != NULL; x = x->next) {
            x->hnext = nbk[x->hash & (nb - 1)];
            nbk[x->hash & (nb - 1)] = x;
        }
        free(a->b);
        a->b = nbk;
        a->nb = nb;
    }
    e = xcalloc(1, sizeof(*e));
    e->key = str_ref(key);
    e->hash = h;
    e->val = mk_uninit();
    e->hnext = a->b[h & (a->nb - 1)];
    a->b[h & (a->nb - 1)] = e;
    e->prev = a->last;
    if (a->last)
        a->last->next = e;
    else
        a->first = e;
    a->last = e;
    a->n++;
    return e;
}

static struct elem *arr_find_c(struct array *a, const char *key, int create)
{
    struct str *k = str_c(key);
    struct elem *e = arr_find(a, k, create);

    str_unref(k);
    return e;
}

static void arr_delete(struct array *a, struct str *key)
{
    unsigned h = hash_str(key->s, key->len);
    struct elem **pp = &a->b[h & (a->nb - 1)], *e;

    for (; (e = *pp) != NULL; pp = &e->hnext) {
        if (e->hash == h && e->key->len == key->len && memcmp(e->key->s, key->s, key->len) == 0) {
            *pp = e->hnext;
            if (e->prev)
                e->prev->next = e->next;
            else
                a->first = e->next;
            if (e->next)
                e->next->prev = e->prev;
            else
                a->last = e->prev;
            str_unref(e->key);
            cell_free(&e->val);
            free(e);
            a->n--;
            return;
        }
    }
}

static void arr_clear(struct array *a)
{
    struct elem *e = a->first;

    while (e != NULL) {
        struct elem *n = e->next;

        str_unref(e->key);
        cell_free(&e->val);
        free(e);
        e = n;
    }
    memset(a->b, 0, a->nb * sizeof(*a->b));
    a->first = a->last = NULL;
    a->n = 0;
}

static void arr_free(struct array *a)
{
    arr_clear(a);
    free(a->b);
    free(a);
}

/* -------------------------------------------------------- variables */

enum { V_UNSET, V_SCALAR, V_ARRAY };

struct var {
    char *name;
    int type;
    cell val;
    struct array *arr;
    struct var *ref;        /* local slot aliasing a caller's array */
    struct var *hnext;
    int is_nf;
};

static struct var *globals[256];

static struct var *lookup_global(const char *name, int create)
{
    unsigned h = hash_str(name, strlen(name)) & 255;
    struct var *v;

    for (v = globals[h]; v != NULL; v = v->hnext)
        if (strcmp(v->name, name) == 0)
            return v;
    if (!create)
        return NULL;
    v = xcalloc(1, sizeof(*v));
    v->name = xstrdup(name);
    v->type = V_UNSET;
    v->val = mk_uninit();
    v->hnext = globals[h];
    globals[h] = v;
    return v;
}

static struct var *v_NF, *v_FS, *v_RS, *v_OFS, *v_ORS, *v_NR, *v_FNR, *v_SUBSEP, *v_CONVFMT, *v_OFMT,
    *v_RSTART, *v_RLENGTH, *v_FILENAME, *v_ARGC, *v_ARGV, *v_ENVIRON;

static struct str *var_strval(struct var *v)
{
    return cell_str(&v->val);
}

static struct str *var_convfmt(void)
{
    return var_strval(v_CONVFMT);
}

/* ------------------------------------------------------------ lexer */

enum {
    T_EOF, T_NEWLINE, T_LBRACE, T_RBRACE, T_LPAREN, T_RPAREN, T_LBRACKET, T_RBRACKET, T_SEMI, T_COMMA,
    T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PERCENT, T_POW, T_NOT, T_GT, T_LT, T_PIPE, T_QUESTION, T_COLON,
    T_MATCH, T_NOMATCH, T_DOLLAR, T_ASSIGN, T_ADD_ASSIGN, T_SUB_ASSIGN, T_MUL_ASSIGN, T_DIV_ASSIGN,
    T_MOD_ASSIGN, T_POW_ASSIGN, T_EQ, T_LE, T_GE, T_NE, T_INCR, T_DECR, T_AND, T_OR, T_APPEND,
    T_NUMBER, T_STRING, T_ERE, T_NAME, T_FUNC_NAME, T_BUILTIN,
    /* keywords */
    T_BEGIN, T_END, T_FUNCTION, T_GETLINE, T_IF, T_ELSE, T_WHILE, T_FOR, T_DO, T_BREAK, T_CONTINUE,
    T_NEXT, T_NEXTFILE, T_EXIT, T_RETURN, T_DELETE, T_IN, T_PRINT, T_PRINTF
};

static const struct { const char *name; int tok; } keywords[] = {
    { "BEGIN", T_BEGIN }, { "END", T_END }, { "function", T_FUNCTION }, { "func", T_FUNCTION },
    { "getline", T_GETLINE }, { "if", T_IF }, { "else", T_ELSE }, { "while", T_WHILE }, { "for", T_FOR },
    { "do", T_DO }, { "break", T_BREAK }, { "continue", T_CONTINUE }, { "next", T_NEXT },
    { "nextfile", T_NEXTFILE }, { "exit", T_EXIT }, { "return", T_RETURN }, { "delete", T_DELETE },
    { "in", T_IN }, { "print", T_PRINT }, { "printf", T_PRINTF }, { NULL, 0 }
};

enum {
    B_LENGTH, B_SUBSTR, B_INDEX, B_SPLIT, B_SUB, B_GSUB, B_MATCH, B_SPRINTF, B_SIN, B_COS, B_ATAN2, B_EXP,
    B_LOG, B_SQRT, B_INT, B_RAND, B_SRAND, B_TOLOWER, B_TOUPPER, B_SYSTEM, B_CLOSE, B_FFLUSH
};

static const char *const builtin_names[] = {
    "length", "substr", "index", "split", "sub", "gsub", "match", "sprintf", "sin", "cos", "atan2", "exp",
    "log", "sqrt", "int", "rand", "srand", "tolower", "toupper", "system", "close", "fflush", NULL
};

struct lexer {
    const char *src;
    size_t pos;
    int line;
    int tok;
    int last;           /* previous token, to tell / from a regex */
    char *text;         /* NAME, STRING, ERE */
    size_t textlen;
    double num;
    int builtin;
};

static struct lexer lx;

static int lx_peekc(void)
{
    return (unsigned char) lx.src[lx.pos];
}

static int lx_getc(void)
{
    int c = (unsigned char) lx.src[lx.pos];

    if (c)
        lx.pos++;
    if (c == '\n')
        lx.line++;
    return c;
}

static int operand_end(int t)
{
    return t == T_NUMBER || t == T_STRING || t == T_ERE || t == T_NAME || t == T_RPAREN ||
           t == T_RBRACKET || t == T_INCR || t == T_DECR || t == T_BUILTIN || t == T_DOLLAR;
}

static void set_text(struct buf *b)
{
    buf_add(b, "", 0);
    free(lx.text);
    lx.text = b->s;
    lx.textlen = b->len;
}

static void read_string(void)
{
    struct buf b = { 0 };

    for (;;) {
        int c = lx_getc();

        if (c == 0 || c == '\n')
            syntax("non-terminated string");
        if (c == '"')
            break;
        if (c != '\\') {
            buf_addc(&b, c);
            continue;
        }
        c = lx_getc();
        switch (c) {
        case '"': buf_addc(&b, '"'); break;
        case '\\': buf_addc(&b, '\\'); break;
        case '/': buf_addc(&b, '/'); break;
        case 'a': buf_addc(&b, '\a'); break;
        case 'b': buf_addc(&b, '\b'); break;
        case 'f': buf_addc(&b, '\f'); break;
        case 'n': buf_addc(&b, '\n'); break;
        case 'r': buf_addc(&b, '\r'); break;
        case 't': buf_addc(&b, '\t'); break;
        case 'v': buf_addc(&b, '\v'); break;
        case '\n': break;
        case 0: syntax("non-terminated string");
        default:
            if (c >= '0' && c <= '7') {
                int v = c - '0';

                for (int i = 0; i < 2 && lx_peekc() >= '0' && lx_peekc() <= '7'; i++)
                    v = v * 8 + (lx_getc() - '0');
                buf_addc(&b, v);
            } else {
                /* keep unknown escapes for dynamic regexes ("\\." stays \.) */
                buf_addc(&b, '\\');
                buf_addc(&b, c);
            }
        }
    }
    set_text(&b);
}

static void read_regex(void)
{
    struct buf b = { 0 };
    int in_bracket = 0;

    for (;;) {
        int c = lx_getc();

        if (c == 0 || c == '\n')
            syntax("non-terminated regular expression");
        if (c == '/' && !in_bracket)
            break;
        if (c == '[' && !in_bracket) {
            in_bracket = 1;
            buf_addc(&b, c);
            if (lx_peekc() == '^')
                buf_addc(&b, lx_getc());
            if (lx_peekc() == ']')
                buf_addc(&b, lx_getc());
            continue;
        }
        if (c == '[' && in_bracket && (lx_peekc() == ':' || lx_peekc() == '.' || lx_peekc() == '=')) {
            /* [:class:] inside a bracket */
            int d = lx_getc();

            buf_addc(&b, c);
            buf_addc(&b, d);
            while (lx_peekc() && lx_peekc() != '\n' && !(lx_peekc() == d && lx.src[lx.pos + 1] == ']'))
                buf_addc(&b, lx_getc());
            if (lx_peekc() == d) {
                buf_addc(&b, lx_getc());
                buf_addc(&b, lx_getc());
            }
            continue;
        }
        if (c == ']' && in_bracket) {
            in_bracket = 0;
            buf_addc(&b, c);
            continue;
        }
        if (c == '\\') {
            c = lx_getc();
            switch (c) {
            case '/': buf_addc(&b, '/'); break;
            case 'n': buf_addc(&b, '\n'); break;
            case 't': buf_addc(&b, '\t'); break;
            case 'r': buf_addc(&b, '\r'); break;
            case 'f': buf_addc(&b, '\f'); break;
            case 'v': buf_addc(&b, '\v'); break;
            case 'a': buf_addc(&b, '\a'); break;
            case 0: case '\n': syntax("non-terminated regular expression");
            default:
                buf_addc(&b, '\\');
                buf_addc(&b, c);
            }
            continue;
        }
        buf_addc(&b, c);
    }
    set_text(&b);
}

#define TWO(c2, t2, t1) do { if (lx_peekc() == (c2)) { lx_getc(); return (t2); } return (t1); } while (0)

static int lex_raw(void)
{
    int c;

    for (;;) {
        c = lx_peekc();
        if (c == ' ' || c == '\t' || c == '\r') {
            lx_getc();
        } else if (c == '\\' && lx.src[lx.pos + 1] == '\n') {
            lx_getc();
            lx_getc();
        } else if (c == '\\' && lx.src[lx.pos + 1] == '\r' && lx.src[lx.pos + 2] == '\n') {
            lx_getc();
            lx_getc();
            lx_getc();
        } else if (c == '#') {
            while (lx_peekc() && lx_peekc() != '\n')
                lx_getc();
        } else {
            break;
        }
    }
    c = lx_getc();
    switch (c) {
    case 0: return T_EOF;
    case '\n': return T_NEWLINE;
    case '{': return T_LBRACE;
    case '}': return T_RBRACE;
    case '(': return T_LPAREN;
    case ')': return T_RPAREN;
    case '[': return T_LBRACKET;
    case ']': return T_RBRACKET;
    case ';': return T_SEMI;
    case ',': return T_COMMA;
    case '?': return T_QUESTION;
    case ':': return T_COLON;
    case '~': return T_MATCH;
    case '$': return T_DOLLAR;
    case '+':
        if (lx_peekc() == '+') { lx_getc(); return T_INCR; }
        TWO('=', T_ADD_ASSIGN, T_PLUS);
    case '-':
        if (lx_peekc() == '-') { lx_getc(); return T_DECR; }
        TWO('=', T_SUB_ASSIGN, T_MINUS);
    case '*':
        if (lx_peekc() == '*') {
            lx_getc();
            TWO('=', T_POW_ASSIGN, T_POW);
        }
        TWO('=', T_MUL_ASSIGN, T_STAR);
    case '%': TWO('=', T_MOD_ASSIGN, T_PERCENT);
    case '^': TWO('=', T_POW_ASSIGN, T_POW);
    case '!':
        if (lx_peekc() == '~') { lx_getc(); return T_NOMATCH; }
        TWO('=', T_NE, T_NOT);
    case '>':
        if (lx_peekc() == '>') { lx_getc(); return T_APPEND; }
        TWO('=', T_GE, T_GT);
    case '<': TWO('=', T_LE, T_LT);
    case '|': TWO('|', T_OR, T_PIPE);
    case '&':
        if (lx_peekc() == '&') { lx_getc(); return T_AND; }
        syntax("unexpected &");
    case '=': TWO('=', T_EQ, T_ASSIGN);
    case '/':
        if (!operand_end(lx.last)) {
            read_regex();
            return T_ERE;
        }
        TWO('=', T_DIV_ASSIGN, T_SLASH);
    case '"':
        read_string();
        return T_STRING;
    }
    if (isdigit(c) || (c == '.' && isdigit(lx_peekc()))) {
        size_t start = lx.pos - 1, n = scan_number(lx.src + start);
        char tmp[256];

        if (n >= sizeof(tmp))
            syntax("number too long");
        memcpy(tmp, lx.src + start, n);
        tmp[n] = '\0';
        lx.num = strtod(tmp, NULL);
        lx.pos = start + n;
        return T_NUMBER;
    }
    if (isalpha(c) || c == '_') {
        size_t start = lx.pos - 1;

        while (isalnum(lx_peekc()) || lx_peekc() == '_')
            lx_getc();
        free(lx.text);
        lx.textlen = lx.pos - start;
        lx.text = xmalloc(lx.textlen + 1);
        memcpy(lx.text, lx.src + start, lx.textlen);
        lx.text[lx.textlen] = '\0';
        for (int i = 0; keywords[i].name; i++)
            if (strcmp(lx.text, keywords[i].name) == 0)
                return keywords[i].tok;
        for (int i = 0; builtin_names[i]; i++) {
            if (strcmp(lx.text, builtin_names[i]) == 0) {
                lx.builtin = i;
                return T_BUILTIN;
            }
        }
        if (lx_peekc() == '(')
            return T_FUNC_NAME;
        return T_NAME;
    }
    {
        char msg[40];

        snprintf(msg, sizeof(msg), "unexpected character '%c'", c);
        syntax(msg);
    }
}

static void next_tok(void)
{
    lx.last = lx.tok;
    lx.tok = lex_raw();
    lineno = lx.line;
}

/* Lexer snapshot for lookahead */
struct lxsave {
    struct lexer l;
    char *text;
};

static struct lxsave lx_save(void)
{
    struct lxsave s;

    s.l = lx;
    s.text = NULL;
    if (lx.text) {
        s.text = xmalloc(lx.textlen + 1);
        memcpy(s.text, lx.text, lx.textlen + 1);
    }
    return s;
}

static void lx_restore(struct lxsave *s)
{
    free(lx.text);
    lx = s->l;
    lx.text = s->text;
    lineno = lx.line;
}

/* ----------------------------------------------------------- the tree */

enum {
    /* expressions */
    N_NUM, N_STR, N_REGEX, N_VAR, N_LOCAL, N_INDEX, N_FIELD, N_ASSIGN, N_COND, N_OR, N_AND, N_IN, N_MATCH,
    N_NOMATCH, N_LT, N_LE, N_NE, N_EQ, N_GT, N_GE, N_CONCAT, N_ADD, N_SUB, N_MUL, N_DIV, N_MOD, N_POW,
    N_NOT, N_NEG, N_PLUS, N_PREINC, N_PREDEC, N_POSTINC, N_POSTDEC, N_CALL, N_BUILTIN, N_GETLINE,
    N_GROUP,
    /* statements */
    S_EXPR, S_PRINT, S_PRINTF, S_IF, S_WHILE, S_DO, S_FOR, S_FORIN, S_BLOCK, S_NEXT, S_NEXTFILE, S_EXIT,
    S_RETURN, S_BREAK, S_CONTINUE, S_DELETE, S_DELETE_ALL
};

/* getline sources */
enum { G_MAIN, G_FILE, G_CMD };

struct func;

struct node {
    int type;
    int op;                 /* assignment token, builtin, getline source, redirection */
    struct node *a, *b, *c, *d;
    struct node *next;      /* lists: statements, arguments, subscripts */
    double num;
    struct str *s;
    regex_t *re;
    struct var *var;
    int local;              /* parameter slot */
    char *fname;
    struct func *fn;
};

struct func {
    char *name;
    int nparams;
    char **params;
    struct node *body;
    int defined;
    struct func *next;
};

static struct func *funcs;
static struct func *cur_func;   /* while parsing a function body */

static struct node *mknode(int type)
{
    struct node *n = xcalloc(1, sizeof(*n));

    n->type = type;
    return n;
}

static struct node *mk2(int type, struct node *a, struct node *b)
{
    struct node *n = mknode(type);

    n->a = a;
    n->b = b;
    return n;
}

static struct func *find_func(const char *name, int create)
{
    struct func *f;

    for (f = funcs; f != NULL; f = f->next)
        if (strcmp(f->name, name) == 0)
            return f;
    if (!create)
        return NULL;
    f = xcalloc(1, sizeof(*f));
    f->name = xstrdup(name);
    f->next = funcs;
    funcs = f;
    return f;
}

/* ---------------------------------------------------------- regexes */

static void re_compile(regex_t *re, const char *src)
{
    int rc = regcomp(re, *src ? src : "()", REG_EXTENDED);

    if (rc != 0) {
        char msg[128];

        regerror(rc, re, msg, sizeof(msg));
        fatal("regular expression /%s/: %s", src, msg);
    }
}

struct recache {
    struct str *src;
    regex_t re;
    struct recache *next;
};

static struct recache *recache;
static int nrecache;

/* Dynamic regex from a string, cached */
static regex_t *dyn_re(struct str *s)
{
    struct recache *r;

    for (r = recache; r != NULL; r = r->next)
        if (r->src->len == s->len && memcmp(r->src->s, s->s, s->len) == 0)
            return &r->re;
    if (nrecache >= 64) {
        while (recache != NULL) {
            struct recache *n = recache->next;

            regfree(&recache->re);
            str_unref(recache->src);
            free(recache);
            recache = n;
        }
        nrecache = 0;
    }
    r = xmalloc(sizeof(*r));
    re_compile(&r->re, s->s);
    r->src = str_ref(s);
    r->next = recache;
    recache = r;
    nrecache++;
    return &r->re;
}

static int re_exec(regex_t *re, const char *s, size_t len, size_t from, regmatch_t *m)
{
    regmatch_t tmp;

    if (m == NULL)
        m = &tmp;
    m->rm_so = (regoff_t) from;
    m->rm_eo = (regoff_t) len;
    return regexec(re, s, 1, m, REG_STARTEND | (from > 0 ? REG_NOTBOL : 0)) == 0;
}

/* ----------------------------------------------------------- parser */

static int print_ctx;           /* inside print arguments: > is a redirection */

static void expect(int t, const char *what)
{
    if (lx.tok != t) {
        char msg[64];

        snprintf(msg, sizeof(msg), "expected %s", what);
        syntax(msg);
    }
    next_tok();
}

static void opt_newlines(void)
{
    while (lx.tok == T_NEWLINE)
        next_tok();
}

static int is_lvalue(struct node *n)
{
    return n->type == N_VAR || n->type == N_LOCAL || n->type == N_INDEX || n->type == N_FIELD;
}

/* (x) -> x */
static struct node *ungroup(struct node *n)
{
    while (n->type == N_GROUP && n->a->next == NULL)
        n = n->a;
    return n;
}

static struct node *parse_expr(void);
static struct node *parse_unary(void);
static struct node *parse_concat(void);
static struct node *parse_stmt(void);
static struct node *parse_block(void);

/* A variable reference: function parameter or global */
static struct node *var_node(const char *name)
{
    struct node *n;

    if (cur_func != NULL) {
        for (int i = 0; i < cur_func->nparams; i++) {
            if (strcmp(cur_func->params[i], name) == 0) {
                n = mknode(N_LOCAL);
                n->local = i;
                return n;
            }
        }
    }
    if (find_func(name, 0) != NULL)
        syntax("function name used as a variable");
    n = mknode(N_VAR);
    n->var = lookup_global(name, 1);
    return n;
}

static struct node *parse_expr_list(int *count)
{
    struct node *head = NULL, **tail = &head;
    int n = 0;

    for (;;) {
        *tail = parse_expr();
        tail = &(*tail)->next;
        n++;
        if (lx.tok != T_COMMA)
            break;
        next_tok();
        opt_newlines();
    }
    if (count)
        *count = n;
    return head;
}

/* NAME or NAME[...] */
static struct node *parse_name_ref(void)
{
    char *name = xstrdup(lx.text);
    struct node *n;

    next_tok();
    n = var_node(name);
    free(name);
    if (lx.tok == T_LBRACKET) {
        struct node *ix = mknode(N_INDEX);
        int saved = print_ctx;

        next_tok();
        print_ctx = 0;
        ix->a = n;
        ix->b = parse_expr_list(NULL);
        print_ctx = saved;
        expect(T_RBRACKET, "]");
        n = ix;
    }
    return n;
}

static struct node *parse_primary(void);

/* the optional lvalue after getline */
static struct node *parse_getline_var(void)
{
    if (lx.tok == T_NAME)
        return parse_name_ref();
    if (lx.tok == T_DOLLAR) {
        struct node *n = mknode(N_FIELD);

        next_tok();
        n->a = parse_primary();
        return n;
    }
    return NULL;
}

static struct node *parse_array_name(void)
{
    struct node *n;

    if (lx.tok != T_NAME)
        syntax("expected an array name");
    n = var_node(lx.text);
    next_tok();
    return n;
}

static struct node *parse_primary(void)
{
    struct node *n;

    switch (lx.tok) {
    case T_NUMBER:
        n = mknode(N_NUM);
        n->num = lx.num;
        next_tok();
        return n;
    case T_STRING:
        n = mknode(N_STR);
        n->s = str_new(lx.text, lx.textlen);
        next_tok();
        return n;
    case T_ERE:
        n = mknode(N_REGEX);
        n->s = str_new(lx.text, lx.textlen);
        n->re = xmalloc(sizeof(*n->re));
        re_compile(n->re, lx.text);
        next_tok();
        return n;
    case T_LPAREN: {
        int saved = print_ctx;

        next_tok();
        print_ctx = 0;
        n = mknode(N_GROUP);
        n->a = parse_expr_list(NULL);
        print_ctx = saved;
        expect(T_RPAREN, ")");
        if (n->a->next != NULL && lx.tok == T_IN) {
            struct node *in = mknode(N_IN);

            next_tok();
            in->a = n;
            in->b = parse_array_name();
            return in;
        }
        return n;
    }
    case T_DOLLAR:
        next_tok();
        n = mknode(N_FIELD);
        if (lx.tok == T_INCR || lx.tok == T_DECR || lx.tok == T_MINUS || lx.tok == T_PLUS ||
            lx.tok == T_NOT) {
            int t = lx.tok;
            struct node *p;

            next_tok();
            p = mknode(t == T_INCR ? N_PREINC : t == T_DECR ? N_PREDEC
                       : t == T_MINUS ? N_NEG : t == T_PLUS ? N_PLUS : N_NOT);
            p->a = parse_primary();
            if ((t == T_INCR || t == T_DECR) && !is_lvalue(p->a))
                syntax("++ or -- needs a variable");
            n->a = p;
        } else {
            n->a = parse_primary();
        }
        return n;
    case T_NOT: case T_MINUS: case T_PLUS: {
        int t = lx.tok;

        next_tok();
        n = mknode(t == T_NOT ? N_NOT : t == T_MINUS ? N_NEG : N_PLUS);
        n->a = parse_unary();
        return n;
    }
    case T_INCR: case T_DECR: {
        int t = lx.tok;

        next_tok();
        n = mknode(t == T_INCR ? N_PREINC : N_PREDEC);
        n->a = ungroup(parse_primary());
        if (!is_lvalue(n->a))
            syntax("++ or -- needs a variable");
        return n;
    }
    case T_NAME:
        return parse_name_ref();
    case T_FUNC_NAME: {
        int saved = print_ctx;

        n = mknode(N_CALL);
        n->fname = xstrdup(lx.text);
        next_tok();
        expect(T_LPAREN, "(");
        print_ctx = 0;
        opt_newlines();
        if (lx.tok != T_RPAREN)
            n->a = parse_expr_list(NULL);
        opt_newlines();
        print_ctx = saved;
        expect(T_RPAREN, ")");
        return n;
    }
    case T_BUILTIN: {
        int saved = print_ctx;

        n = mknode(N_BUILTIN);
        n->op = lx.builtin;
        next_tok();
        if (lx.tok == T_LPAREN) {
            next_tok();
            print_ctx = 0;
            opt_newlines();
            if (lx.tok != T_RPAREN)
                n->a = parse_expr_list(NULL);
            opt_newlines();
            print_ctx = saved;
            expect(T_RPAREN, ")");
        } else if (n->op != B_LENGTH) {
            syntax("expected ( after a built-in function");
        }
        return n;
    }
    case T_GETLINE:
        next_tok();
        n = mknode(N_GETLINE);
        n->op = G_MAIN;
        n->a = parse_getline_var();
        if (lx.tok == T_LT) {
            next_tok();
            n->op = G_FILE;
            n->b = parse_primary();
        }
        return n;
    default:
        syntax("unexpected token in expression");
    }
}

static struct node *parse_postfix(void)
{
    struct node *n = parse_primary();

    if ((lx.tok == T_INCR || lx.tok == T_DECR) && is_lvalue(n)) {
        struct node *p = mknode(lx.tok == T_INCR ? N_POSTINC : N_POSTDEC);

        next_tok();
        p->a = n;
        return p;
    }
    return n;
}

static struct node *parse_power(void)
{
    struct node *n = parse_postfix();

    if (lx.tok == T_POW) {
        next_tok();
        /* right associative; the exponent may carry a unary sign */
        if (lx.tok == T_MINUS || lx.tok == T_PLUS || lx.tok == T_NOT) {
            int t = lx.tok;
            struct node *u;

            next_tok();
            u = mknode(t == T_MINUS ? N_NEG : t == T_PLUS ? N_PLUS : N_NOT);
            u->a = parse_power();
            return mk2(N_POW, n, u);
        }
        return mk2(N_POW, n, parse_power());
    }
    return n;
}

static struct node *parse_unary(void)
{
    if (lx.tok == T_NOT || lx.tok == T_MINUS || lx.tok == T_PLUS) {
        int t = lx.tok;
        struct node *n;

        next_tok();
        n = mknode(t == T_NOT ? N_NOT : t == T_MINUS ? N_NEG : N_PLUS);
        n->a = parse_unary();
        return n;
    }
    return parse_power();
}

static struct node *parse_mul(void)
{
    struct node *n = parse_unary();

    while (lx.tok == T_STAR || lx.tok == T_SLASH || lx.tok == T_PERCENT) {
        int t = lx.tok;

        next_tok();
        n = mk2(t == T_STAR ? N_MUL : t == T_SLASH ? N_DIV : N_MOD, n, parse_unary());
    }
    return n;
}

static struct node *parse_add(void)
{
    struct node *n = parse_mul();

    while (lx.tok == T_PLUS || lx.tok == T_MINUS) {
        int t = lx.tok;

        next_tok();
        n = mk2(t == T_PLUS ? N_ADD : N_SUB, n, parse_mul());
    }
    return n;
}

static int starts_concat(int t)
{
    return t == T_NUMBER || t == T_STRING || t == T_ERE || t == T_NAME || t == T_FUNC_NAME ||
           t == T_BUILTIN || t == T_DOLLAR || t == T_LPAREN || t == T_NOT || t == T_INCR ||
           t == T_DECR || t == T_MINUS;
}

static struct node *parse_concat(void)
{
    struct node *n = parse_add();

    /* a leading - binds as subtraction in parse_add, so it never gets here */
    while (starts_concat(lx.tok) && lx.tok != T_MINUS)
        n = mk2(N_CONCAT, n, parse_add());
    return n;
}

/* expr | getline [var] */
static struct node *parse_pipe_getline(struct node *n)
{
    while (lx.tok == T_PIPE) {
        struct lxsave s = lx_save();
        struct node *g;

        next_tok();
        if (lx.tok != T_GETLINE) {
            lx_restore(&s);
            break;
        }
        free(s.text);
        next_tok();
        g = mknode(N_GETLINE);
        g->op = G_CMD;
        g->b = n;
        g->a = parse_getline_var();
        n = g;
    }
    return n;
}

static struct node *parse_rel(void)
{
    struct node *n = parse_pipe_getline(parse_concat());
    int type;

    switch (lx.tok) {
    case T_LT: type = N_LT; break;
    case T_LE: type = N_LE; break;
    case T_NE: type = N_NE; break;
    case T_EQ: type = N_EQ; break;
    case T_GE: type = N_GE; break;
    case T_GT:
        if (print_ctx)
            return n;
        type = N_GT;
        break;
    default:
        return n;
    }
    next_tok();
    return mk2(type, n, parse_pipe_getline(parse_concat()));
}

static struct node *parse_match(void)
{
    struct node *n = parse_rel();

    while (lx.tok == T_MATCH || lx.tok == T_NOMATCH) {
        int t = lx.tok;

        next_tok();
        n = mk2(t == T_MATCH ? N_MATCH : N_NOMATCH, n, parse_rel());
    }
    return n;
}

static struct node *parse_in(void)
{
    struct node *n = parse_match();

    while (lx.tok == T_IN) {
        struct node *in = mknode(N_IN);

        next_tok();
        in->a = n;
        in->b = parse_array_name();
        n = in;
    }
    return n;
}

static struct node *parse_and(void)
{
    struct node *n = parse_in();

    while (lx.tok == T_AND) {
        next_tok();
        opt_newlines();
        n = mk2(N_AND, n, parse_in());
    }
    return n;
}

static struct node *parse_or(void)
{
    struct node *n = parse_and();

    while (lx.tok == T_OR) {
        next_tok();
        opt_newlines();
        n = mk2(N_OR, n, parse_and());
    }
    return n;
}

static struct node *parse_ternary(void)
{
    struct node *n = parse_or();

    if (lx.tok == T_QUESTION) {
        struct node *c = mknode(N_COND);

        next_tok();
        opt_newlines();
        c->a = n;
        c->b = parse_ternary();
        opt_newlines();
        expect(T_COLON, ":");
        opt_newlines();
        c->c = parse_ternary();
        return c;
    }
    return n;
}

static int assign_tok(int t)
{
    return t == T_ASSIGN || t == T_ADD_ASSIGN || t == T_SUB_ASSIGN || t == T_MUL_ASSIGN ||
           t == T_DIV_ASSIGN || t == T_MOD_ASSIGN || t == T_POW_ASSIGN;
}

static struct node *parse_expr(void)
{
    struct node *n = parse_ternary();

    if (assign_tok(lx.tok)) {
        struct node *a = mknode(N_ASSIGN);

        n = ungroup(n);
        if (!is_lvalue(n))
            syntax("assignment to a non-variable");
        switch (lx.tok) {
        case T_ADD_ASSIGN: a->op = N_ADD; break;
        case T_SUB_ASSIGN: a->op = N_SUB; break;
        case T_MUL_ASSIGN: a->op = N_MUL; break;
        case T_DIV_ASSIGN: a->op = N_DIV; break;
        case T_MOD_ASSIGN: a->op = N_MOD; break;
        case T_POW_ASSIGN: a->op = N_POW; break;
        default: a->op = 0; break;      /* plain = */
        }
        next_tok();
        opt_newlines();
        a->a = n;
        a->b = parse_expr();
        return a;
    }
    return n;
}

static void end_simple(void)
{
    if (lx.tok == T_SEMI || lx.tok == T_NEWLINE) {
        next_tok();
        opt_newlines();
        return;
    }
    if (lx.tok == T_RBRACE || lx.tok == T_EOF)
        return;
    syntax("expected ; or newline");
}

static struct node *parse_simple_stmt(void)
{
    struct node *n;

    switch (lx.tok) {
    case T_PRINT: case T_PRINTF: {
        int t = lx.tok, count = 0;

        next_tok();
        n = mknode(t == T_PRINT ? S_PRINT : S_PRINTF);
        print_ctx = 1;
        if (lx.tok != T_SEMI && lx.tok != T_NEWLINE && lx.tok != T_RBRACE && lx.tok != T_GT &&
            lx.tok != T_APPEND && lx.tok != T_PIPE && lx.tok != T_EOF)
            n->a = parse_expr_list(&count);
        print_ctx = 0;
        /* print (a, b) */
        if (count == 1 && n->a->type == N_GROUP && n->a->a->next != NULL)
            n->a = n->a->a;
        if (t == T_PRINTF && n->a == NULL)
            syntax("printf: no format");
        if (lx.tok == T_GT || lx.tok == T_APPEND || lx.tok == T_PIPE) {
            n->op = lx.tok;
            next_tok();
            n->b = parse_concat();
        }
        return n;
    }
    case T_DELETE: {
        struct node *v;

        next_tok();
        v = parse_array_name();
        if (lx.tok == T_LBRACKET) {
            n = mknode(S_DELETE);
            next_tok();
            n->a = v;
            n->b = parse_expr_list(NULL);
            expect(T_RBRACKET, "]");
        } else {
            n = mknode(S_DELETE_ALL);
            n->a = v;
        }
        return n;
    }
    default:
        n = mknode(S_EXPR);
        n->a = parse_expr();
        return n;
    }
}

/* body of while/for: a lone ; is an empty statement */
static struct node *parse_body(void)
{
    if (lx.tok == T_SEMI) {
        next_tok();
        opt_newlines();
        return mknode(S_BLOCK);
    }
    opt_newlines();
    return parse_stmt();
}

static struct node *parse_stmt(void)
{
    struct node *n;

    switch (lx.tok) {
    case T_LBRACE:
        n = parse_block();
        return n;
    case T_IF:
        next_tok();
        expect(T_LPAREN, "(");
        n = mknode(S_IF);
        n->a = parse_expr();
        expect(T_RPAREN, ")");
        n->b = parse_body();
        {
            /* else may follow after newlines or a ; */
            struct lxsave s = lx_save();

            while (lx.tok == T_NEWLINE || lx.tok == T_SEMI)
                next_tok();
            if (lx.tok == T_ELSE) {
                free(s.text);
                next_tok();
                opt_newlines();
                n->c = parse_stmt();
            } else {
                lx_restore(&s);
            }
        }
        return n;
    case T_WHILE:
        next_tok();
        expect(T_LPAREN, "(");
        n = mknode(S_WHILE);
        n->a = parse_expr();
        expect(T_RPAREN, ")");
        n->b = parse_body();
        return n;
    case T_DO:
        next_tok();
        opt_newlines();
        n = mknode(S_DO);
        n->b = parse_stmt();
        while (lx.tok == T_NEWLINE || lx.tok == T_SEMI)
            next_tok();
        expect(T_WHILE, "while");
        expect(T_LPAREN, "(");
        n->a = parse_expr();
        expect(T_RPAREN, ")");
        end_simple();
        return n;
    case T_FOR: {
        struct lxsave s;

        next_tok();
        expect(T_LPAREN, "(");
        s = lx_save();
        if (lx.tok == T_NAME) {
            struct node *var = parse_name_ref();

            if (var->type != N_INDEX && lx.tok == T_IN) {
                next_tok();
                if (lx.tok == T_NAME) {
                    struct node *arr = parse_array_name();

                    if (lx.tok == T_RPAREN) {
                        free(s.text);
                        next_tok();
                        n = mknode(S_FORIN);
                        n->a = var;
                        n->b = arr;
                        n->c = parse_body();
                        return n;
                    }
                }
            }
        }
        lx_restore(&s);
        n = mknode(S_FOR);
        if (lx.tok != T_SEMI)
            n->a = parse_simple_stmt();
        expect(T_SEMI, ";");
        opt_newlines();
        if (lx.tok != T_SEMI)
            n->b = parse_expr();
        expect(T_SEMI, ";");
        opt_newlines();
        if (lx.tok != T_RPAREN)
            n->c = parse_simple_stmt();
        expect(T_RPAREN, ")");
        n->d = parse_body();
        return n;
    }
    case T_SEMI:
        next_tok();
        opt_newlines();
        return mknode(S_BLOCK);
    case T_NEXT: case T_NEXTFILE: case T_BREAK: case T_CONTINUE:
        n = mknode(lx.tok == T_NEXT ? S_NEXT : lx.tok == T_NEXTFILE ? S_NEXTFILE
                   : lx.tok == T_BREAK ? S_BREAK : S_CONTINUE);
        next_tok();
        end_simple();
        return n;
    case T_EXIT: case T_RETURN:
        n = mknode(lx.tok == T_EXIT ? S_EXIT : S_RETURN);
        if (n->type == S_RETURN && cur_func == NULL)
            syntax("return outside a function");
        next_tok();
        if (lx.tok != T_SEMI && lx.tok != T_NEWLINE && lx.tok != T_RBRACE && lx.tok != T_EOF)
            n->a = parse_expr();
        end_simple();
        return n;
    default:
        n = parse_simple_stmt();
        end_simple();
        return n;
    }
}

static struct node *parse_block(void)
{
    struct node *blk = mknode(S_BLOCK), **tail = &blk->a;

    expect(T_LBRACE, "{");
    for (;;) {
        while (lx.tok == T_SEMI || lx.tok == T_NEWLINE)
            next_tok();
        if (lx.tok == T_RBRACE)
            break;
        if (lx.tok == T_EOF)
            syntax("unexpected end of program, missing }");
        *tail = parse_stmt();
        tail = &(*tail)->next;
    }
    next_tok();
    return blk;
}

/* rules */
struct rule {
    struct node *pat1, *pat2;   /* NULL: always */
    struct node *action;        /* NULL: print $0 */
    int in_range;
    struct rule *next;
};

static struct node *begin_actions, **begin_tail = &begin_actions;
static struct node *end_actions, **end_tail = &end_actions;
static struct rule *rules, **rules_tail = &rules;

static void parse_function(void)
{
    struct func *f;
    struct var *g;

    next_tok();
    if (lx.tok != T_NAME && lx.tok != T_FUNC_NAME)
        syntax("expected a function name");
    f = find_func(lx.text, 1);
    if (f->defined)
        syntax("function defined twice");
    g = lookup_global(lx.text, 0);
    if (g != NULL)
        syntax("function name already used as a variable");
    f->defined = 1;
    next_tok();
    expect(T_LPAREN, "(");
    opt_newlines();
    while (lx.tok == T_NAME) {
        f->params = xrealloc(f->params, (size_t) (f->nparams + 1) * sizeof(char *));
        f->params[f->nparams++] = xstrdup(lx.text);
        next_tok();
        if (lx.tok != T_COMMA)
            break;
        next_tok();
        opt_newlines();
    }
    opt_newlines();
    expect(T_RPAREN, ")");
    opt_newlines();
    cur_func = f;
    f->body = parse_block();
    cur_func = NULL;
}

static void parse_program(const char *src)
{
    lx.src = src;
    lx.pos = 0;
    lx.line = 1;
    lx.tok = T_NEWLINE;
    next_tok();
    for (;;) {
        while (lx.tok == T_NEWLINE || lx.tok == T_SEMI)
            next_tok();
        if (lx.tok == T_EOF)
            break;
        if (lx.tok == T_FUNCTION) {
            parse_function();
            continue;
        }
        if (lx.tok == T_BEGIN || lx.tok == T_END) {
            int t = lx.tok;
            struct node *b;

            next_tok();
            opt_newlines();
            if (lx.tok != T_LBRACE)
                syntax("BEGIN and END need an action");
            b = parse_block();
            if (t == T_BEGIN) {
                *begin_tail = b;
                begin_tail = &b->next;
            } else {
                *end_tail = b;
                end_tail = &b->next;
            }
            continue;
        }
        {
            struct rule *r = xcalloc(1, sizeof(*r));

            if (lx.tok != T_LBRACE) {
                r->pat1 = parse_expr();
                if (lx.tok == T_COMMA) {
                    next_tok();
                    opt_newlines();
                    r->pat2 = parse_expr();
                }
            }
            if (lx.tok == T_LBRACE)
                r->action = parse_block();
            else if (lx.tok != T_NEWLINE && lx.tok != T_SEMI && lx.tok != T_EOF)
                syntax("unexpected token after a pattern");
            *rules_tail = r;
            rules_tail = &r->next;
        }
    }
}

/* --------------------------------------------------------- run time */

/* function call frames */
struct frame {
    struct var *locals;
    int nlocals;
};

static struct frame *frame;     /* current frame, NULL at top level */
static cell retval;

enum { R_NORMAL, R_BREAK, R_CONTINUE, R_NEXT, R_NEXTFILE, R_EXIT, R_RETURN };

static int exit_code;
static int pending_jump;        /* next/nextfile/exit raised inside a function */

/* record and fields */
static cell record;             /* $0 */
static cell *fields;            /* fields[1..nf] */
static int nf, fields_cap;
static int fields_valid = 1;    /* fields reflect record */
static int record_valid = 1;    /* record reflects fields */

static struct var *deref(struct var *v)
{
    while (v->ref)
        v = v->ref;
    return v;
}

static struct var *node_var(struct node *n)
{
    return n->type == N_VAR ? n->var : &frame->locals[n->local];
}

/* The variable a NAME node refers to, used as an array */
static struct var *array_var(struct node *n)
{
    struct var *v = deref(node_var(n));

    if (v->type == V_UNSET) {
        v->type = V_ARRAY;
        v->arr = arr_new();
    } else if (v->type != V_ARRAY) {
        fatal("can't use scalar %s as an array", v->name);
    }
    return v;
}

static struct var *scalar_var(struct node *n)
{
    struct var *v = node_var(n);

    if (v->ref) {
        struct var *t = deref(v);

        if (t->type == V_ARRAY)
            fatal("can't use array %s as a scalar", t->name);
        /* an untyped variable passed in and used as a scalar: local copy */
        v->ref = NULL;
    }
    if (v->type == V_ARRAY)
        fatal("can't use array %s as a scalar", v->name);
    if (v->type == V_UNSET)
        v->type = V_SCALAR;
    return v;
}

/*
 * Splits s with a field separator: " " (blanks, trimmed), "" (one field per
 * character), a single character, or an ERE. In paragraph mode newline
 * always separates fields.
 */
static void split_into(const char *s, size_t len, struct str *fs, int force_re, int paragraph,
                       void (*add)(void *ctx, const char *p, size_t n), void *ctx)
{
    if (len == 0)
        return;
    if (!force_re && fs->len == 1 && fs->s[0] == ' ') {
        size_t i = 0;

        for (;;) {
            size_t start;

            while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n'))
                i++;
            if (i >= len)
                break;
            start = i;
            while (i < len && s[i] != ' ' && s[i] != '\t' && s[i] != '\n')
                i++;
            add(ctx, s + start, i - start);
        }
        return;
    }
    if (fs->len == 0) {
        for (size_t i = 0; i < len; i++)
            add(ctx, s + i, 1);
        return;
    }
    if (!force_re && !paragraph && fs->len == 1 && fs->s[0] != '\\') {
        size_t start = 0;

        for (size_t i = 0; i <= len; i++) {
            if (i == len || s[i] == fs->s[0]) {
                add(ctx, s + start, i - start);
                start = i + 1;
            }
        }
        return;
    }
    {
        struct buf b = { 0 };
        struct str *pat;
        regex_t *re;
        size_t pos = 0, start = 0;

        if (paragraph)
            buf_add(&b, "(", 1);
        if (fs->len == 1 && !force_re && strchr("\\^$.[]|()*+?{}", fs->s[0]) != NULL)
            buf_add(&b, "\\", 1);
        buf_add(&b, fs->s, fs->len);
        if (paragraph)
            buf_add(&b, ")|\n", 3);
        pat = str_from_buf(&b);
        re = dyn_re(pat);
        while (pos < len) {
            regmatch_t m;

            if (!re_exec(re, s, len, pos, &m))
                break;
            if (m.rm_so == m.rm_eo) {
                /* an empty match separates nothing */
                pos = (size_t) m.rm_so + 1;
                continue;
            }
            add(ctx, s + start, (size_t) m.rm_so - start);
            start = pos = (size_t) m.rm_eo;
        }
        add(ctx, s + start, len - start);
        str_unref(pat);
    }
}

static int paragraph_mode(void)
{
    return v_RS->val.flags & C_STR ? v_RS->val.s->len == 0 : 0;
}

static void ensure_fields(int n)
{
    while (n + 1 >= fields_cap) {
        fields_cap = fields_cap ? fields_cap * 2 : 32;
        fields = xrealloc(fields, (size_t) fields_cap * sizeof(*fields));
    }
}

static void field_add(void *ctx, const char *p, size_t n)
{
    (void) ctx;
    ensure_fields(nf + 1);
    fields[++nf] = mk_input(str_new(p, n));
}

static void set_nf_var(void)
{
    cell_free(&v_NF->val);
    v_NF->val = mk_num(nf);
}

static void split_record(void)
{
    struct str *s, *fs;

    if (fields_valid)
        return;
    for (int i = 1; i <= nf; i++)
        cell_free(&fields[i]);
    nf = 0;
    s = cell_str(&record);
    fs = var_strval(v_FS);
    split_into(s->s, s->len, fs, 0, paragraph_mode(), field_add, NULL);
    str_unref(fs);
    str_unref(s);
    fields_valid = 1;
    set_nf_var();
}

static void rebuild_record(void)
{
    struct buf b = { 0 };
    struct str *ofs;

    if (record_valid)
        return;
    ofs = var_strval(v_OFS);
    buf_add(&b, "", 0);
    for (int i = 1; i <= nf; i++) {
        struct str *f = cell_str(&fields[i]);

        if (i > 1)
            buf_add(&b, ofs->s, ofs->len);
        buf_add(&b, f->s, f->len);
        str_unref(f);
    }
    str_unref(ofs);
    cell_free(&record);
    record = mk_input(str_from_buf(&b));
    record_valid = 1;
}

static void set_record(struct str *s)     /* takes the reference */
{
    cell_free(&record);
    record = mk_input(s);
    record_valid = 1;
    fields_valid = 0;
    split_record();
}

static void set_nf(int n)
{
    split_record();
    if (n < 0)
        n = 0;
    if (n > 1000000)
        fatal("NF set too large: %d", n);
    for (int i = n + 1; i <= nf; i++)
        cell_free(&fields[i]);
    ensure_fields(n);
    for (int i = nf + 1; i <= n; i++)
        fields[i] = mk_uninit();
    nf = n;
    record_valid = 0;
    set_nf_var();
}

static cell get_field(double d)
{
    int i = (int) d;

    if (d < 0)
        fatal("trying to access out of range field %d", i);
    if (i == 0) {
        rebuild_record();
        return cell_dup(&record);
    }
    split_record();
    if (i > nf)
        return mk_uninit();
    return cell_dup(&fields[i]);
}

static void set_field(double d, cell c)        /* takes c */
{
    int i = (int) d;

    if (d < 0)
        fatal("trying to access out of range field %d", i);
    if (i == 0) {
        struct str *s = cell_str(&c);

        cell_free(&c);
        set_record(s);
        return;
    }
    split_record();
    if (i > nf)
        set_nf(i);
    cell_free(&fields[i]);
    fields[i] = c;
    record_valid = 0;
}

static void set_var_cell(struct var *v, cell c)   /* takes c */
{
    cell_free(&v->val);
    v->val = c;
    if (v->is_nf)
        set_nf((int) cell_num(&v->val));
}

/* ---- streams ---- */

enum { ST_IN_FILE, ST_IN_CMD, ST_OUT_FILE, ST_OUT_CMD };

struct stream {
    char *name;
    int type;
    FILE *fp;
    struct buf rbuf;        /* regex RS: the whole input */
    size_t rpos;
    int loaded;
    struct stream *next;
};

static struct stream *streams;
static struct stream main_stream;

static void flush_all(void)
{
    fflush(stdout);
    for (struct stream *x = streams; x != NULL; x = x->next)
        if (x->type == ST_OUT_FILE || x->type == ST_OUT_CMD)
            fflush(x->fp);
}

static FILE *out_stream(struct str *name, int mode)
{
    struct stream *s;

    if (strcmp(name->s, "/dev/stdout") == 0 || strcmp(name->s, "-") == 0)
        return stdout;
    if (strcmp(name->s, "/dev/stderr") == 0)
        return stderr;
    for (s = streams; s != NULL; s = s->next)
        if ((s->type == ST_OUT_FILE || s->type == ST_OUT_CMD) && strcmp(s->name, name->s) == 0)
            return s->fp;
    s = xcalloc(1, sizeof(*s));
    s->name = xstrdup(name->s);
    if (mode == T_PIPE) {
        flush_all();
        s->type = ST_OUT_CMD;
        s->fp = popen(name->s, "w");
    } else {
        s->type = ST_OUT_FILE;
        s->fp = fopen(name->s, mode == T_APPEND ? "a" : "w");
    }
    if (s->fp == NULL)
        fatal("can't redirect to %s: %s", name->s, strerror(errno));
    s->next = streams;
    streams = s;
    return s->fp;
}

static int close_stream(struct stream *s)
{
    int r = 0;

    if (s->type == ST_OUT_CMD || s->type == ST_IN_CMD) {
        int st = pclose(s->fp);

        r = st == -1 ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : 256 + WTERMSIG(st);
    } else if (s->fp != stdin) {
        r = fclose(s->fp) == 0 ? 0 : -1;
    }
    free(s->rbuf.s);
    free(s->name);
    free(s);
    return r;
}

static int close_named(const char *name)
{
    struct stream **pp = &streams, *s;
    int r = -1;

    flush_all();
    while ((s = *pp) != NULL) {
        if (strcmp(s->name, name) == 0) {
            *pp = s->next;
            r = close_stream(s);
        } else {
            pp = &s->next;
        }
    }
    return r;
}

static void close_all(void)
{
    flush_all();
    while (streams != NULL) {
        struct stream *s = streams;

        streams = s->next;
        close_stream(s);
    }
}

/* Reads a record with the current RS; NULL at end of input */
static struct str *read_record(FILE *fp, struct stream *st)
{
    struct str *rs = var_strval(v_RS), *r = NULL;
    struct buf b = { 0 };
    int c;

    if (rs->len == 0) {
        /* paragraph mode: skip leading newlines, stop at a blank line */
        while ((c = getc(fp)) == '\n')
            ;
        if (c != EOF) {
            for (; c != EOF; c = getc(fp)) {
                if (c == '\n') {
                    int d = getc(fp);

                    if (d == '\n' || d == EOF) {
                        while (d == '\n')
                            d = getc(fp);
                        if (d != EOF)
                            ungetc(d, fp);
                        break;
                    }
                    ungetc(d, fp);
                }
                buf_addc(&b, c);
            }
            r = str_from_buf(&b);
        }
    } else if (rs->len == 1) {
        c = getc(fp);
        if (c != EOF) {
            buf_add(&b, "", 0);
            while (c != EOF && c != (unsigned char) rs->s[0]) {
                buf_addc(&b, c);
                c = getc(fp);
            }
            r = str_from_buf(&b);
        }
    } else {
        /* regex RS: read the whole stream once, then cut it */
        regex_t *re = dyn_re(rs);
        regmatch_t m;

        if (!st->loaded) {
            char tmp[4096];
            size_t n;

            st->rbuf.len = 0;
            st->rpos = 0;
            buf_add(&st->rbuf, "", 0);
            while ((n = fread(tmp, 1, sizeof(tmp), fp)) > 0)
                buf_add(&st->rbuf, tmp, n);
            st->loaded = 1;
        }
        if (st->rpos < st->rbuf.len) {
            if (re_exec(re, st->rbuf.s, st->rbuf.len, st->rpos, &m) && m.rm_eo > m.rm_so) {
                r = str_new(st->rbuf.s + st->rpos, (size_t) m.rm_so - st->rpos);
                st->rpos = (size_t) m.rm_eo;
            } else {
                r = str_new(st->rbuf.s + st->rpos, st->rbuf.len - st->rpos);
                st->rpos = st->rbuf.len;
            }
        }
    }
    str_unref(rs);
    return r;
}

/* ---- main input ---- */

static FILE *main_fp;
static int argv_index = 1;
static int used_file_operand;

static void incr_var(struct var *v)
{
    double n = cell_num(&v->val);

    cell_free(&v->val);
    v->val = mk_num(n + 1);
}

static int is_assignment_operand(const char *s)
{
    const char *eq = strchr(s, '=');

    if (eq == NULL || eq == s || !(isalpha((unsigned char) s[0]) || s[0] == '_'))
        return 0;
    for (const char *p = s; p < eq; p++)
        if (!isalnum((unsigned char) *p) && *p != '_')
            return 0;
    return 1;
}

static struct str *process_escapes(const char *s)
{
    struct buf b = { 0 };

    buf_add(&b, "", 0);
    for (; *s; s++) {
        if (*s != '\\' || s[1] == '\0') {
            buf_addc(&b, *s);
            continue;
        }
        s++;
        switch (*s) {
        case 'n': buf_addc(&b, '\n'); break;
        case 't': buf_addc(&b, '\t'); break;
        case 'r': buf_addc(&b, '\r'); break;
        case '\\': buf_addc(&b, '\\'); break;
        case '"': buf_addc(&b, '"'); break;
        case '/': buf_addc(&b, '/'); break;
        case 'a': buf_addc(&b, '\a'); break;
        case 'b': buf_addc(&b, '\b'); break;
        case 'f': buf_addc(&b, '\f'); break;
        case 'v': buf_addc(&b, '\v'); break;
        default:
            if (*s >= '0' && *s <= '7') {
                int v = *s - '0';

                for (int i = 0; i < 2 && s[1] >= '0' && s[1] <= '7'; i++)
                    v = v * 8 + (*++s - '0');
                buf_addc(&b, v);
            } else {
                buf_addc(&b, '\\');
                buf_addc(&b, *s);
            }
        }
    }
    return str_from_buf(&b);
}

static void command_assignment(const char *s)
{
    const char *eq = strchr(s, '=');
    char *name = xmalloc((size_t) (eq - s) + 1);
    struct var *v;

    memcpy(name, s, (size_t) (eq - s));
    name[eq - s] = '\0';
    if (find_func(name, 0) != NULL)
        fatal("can't assign to %s: it's a function", name);
    v = lookup_global(name, 1);
    if (v->type == V_ARRAY)
        fatal("can't assign to %s: it's an array", name);
    v->type = V_SCALAR;
    set_var_cell(v, mk_input(process_escapes(eq + 1)));
    free(name);
}

static struct str *argv_elem(int i)
{
    char key[32];
    struct elem *e;

    if (v_ARGV->type != V_ARRAY)
        return NULL;
    snprintf(key, sizeof(key), "%d", i);
    e = arr_find_c(v_ARGV->arr, key, 0);
    return e ? cell_str(&e->val) : NULL;
}

static void reset_main_stream(void)
{
    free(main_stream.rbuf.s);
    memset(&main_stream, 0, sizeof(main_stream));
}

/* Opens the next input file from ARGV; 0 when there is none left */
static int open_next_input(void)
{
    for (;;) {
        int argc = (int) cell_num(&v_ARGC->val);
        struct str *arg;

        reset_main_stream();
        if (argv_index >= argc) {
            if (used_file_operand)
                return 0;
            used_file_operand = 1;
            main_fp = stdin;
            return 1;
        }
        arg = argv_elem(argv_index++);
        if (arg == NULL || arg->len == 0) {
            str_unref(arg);
            continue;
        }
        if (is_assignment_operand(arg->s)) {
            command_assignment(arg->s);
            str_unref(arg);
            continue;
        }
        used_file_operand = 1;
        if (strcmp(arg->s, "-") == 0 || strcmp(arg->s, "/dev/stdin") == 0) {
            main_fp = stdin;
        } else {
            main_fp = fopen(arg->s, "r");
            if (main_fp == NULL) {
                fflush(stdout);
                fprintf(stderr, "%s: can't open file %s: %s\n", progname, arg->s, strerror(errno));
                exit_code = 2;
                str_unref(arg);
                continue;
            }
        }
        set_var_cell(v_FILENAME, mk_str(arg));
        set_var_cell(v_FNR, mk_num(0));
        return 1;
    }
}

static void close_main(void)
{
    if (main_fp != NULL && main_fp != stdin)
        fclose(main_fp);
    main_fp = NULL;
}

/* Next main input record into *out; 0 at the end of all input */
static int next_main_record(struct str **out)
{
    for (;;) {
        struct str *r;

        if (main_fp == NULL && !open_next_input())
            return 0;
        r = read_record(main_fp, &main_stream);
        if (r != NULL) {
            incr_var(v_NR);
            incr_var(v_FNR);
            *out = r;
            return 1;
        }
        close_main();
    }
}

/* ---- evaluation ---- */

static cell eval(struct node *n);
static int exec_list(struct node *n);
static int exec_stmt(struct node *n);

static int cell_true(const cell *c)
{
    if (c->flags & C_UNINIT)
        return 0;
    if (c->flags & C_NUM)       /* numbers and numeric strings */
        return c->num != 0;
    return c->s->len != 0;
}

static int eval_true(struct node *n)
{
    cell c = eval(n);
    int r = cell_true(&c);

    cell_free(&c);
    return r;
}

static double eval_num(struct node *n)
{
    cell c = eval(n);
    double d = cell_num(&c);

    cell_free(&c);
    return d;
}

static struct str *eval_str(struct node *n)
{
    cell c = eval(n);
    struct str *s = cell_str(&c);

    cell_free(&c);
    return s;
}

static int is_numeric_cell(const cell *c)
{
    return (c->flags & (C_UNINIT | C_STRNUM)) || !(c->flags & C_STR);
}

static int compare(const cell *a, const cell *b)
{
    if (is_numeric_cell(a) && is_numeric_cell(b)) {
        double x = cell_num(a), y = cell_num(b);

        return x < y ? -1 : x > y;
    }
    {
        struct str *x = cell_str(a), *y = cell_str(b);
        size_t n = x->len < y->len ? x->len : y->len;
        int r = memcmp(x->s, y->s, n);

        if (r == 0)
            r = x->len < y->len ? -1 : x->len > y->len;
        str_unref(x);
        str_unref(y);
        return r < 0 ? -1 : r > 0;
    }
}

/* Subscript string from an expression list, joined with SUBSEP */
static struct str *subscript(struct node *list)
{
    struct buf b = { 0 };
    struct str *sep;

    if (list->next == NULL)
        return eval_str(list);
    sep = var_strval(v_SUBSEP);
    buf_add(&b, "", 0);
    for (struct node *p = list; p != NULL; p = p->next) {
        struct str *s = eval_str(p);

        if (p != list)
            buf_add(&b, sep->s, sep->len);
        buf_add(&b, s->s, s->len);
        str_unref(s);
    }
    str_unref(sep);
    return str_from_buf(&b);
}

/* Regex for the right side of ~ and for split/sub/gsub/match */
static regex_t *node_regex(struct node *n, struct str **hold)
{
    *hold = NULL;
    if (n->type == N_REGEX)
        return n->re;
    *hold = eval_str(n);
    return dyn_re(*hold);
}

static int match_node(struct node *str, struct node *re)
{
    struct str *hold, *s = eval_str(str);
    regex_t *r = node_regex(re, &hold);
    int m = re_exec(r, s->s, s->len, 0, NULL);

    str_unref(s);
    str_unref(hold);
    return m;
}

/* Assigns to an lvalue node; takes c, returns a copy of the new value */
static cell assign(struct node *lv, cell c)
{
    cell r = cell_dup(&c);

    switch (lv->type) {
    case N_VAR: case N_LOCAL:
        set_var_cell(scalar_var(lv), c);
        break;
    case N_INDEX: {
        struct var *v = array_var(lv->a);
        struct str *k = subscript(lv->b);
        struct elem *e = arr_find(v->arr, k, 1);

        str_unref(k);
        cell_free(&e->val);
        e->val = c;
        break;
    }
    case N_FIELD:
        set_field(eval_num(lv->a), c);
        break;
    default:
        fatal("assignment to a non-variable");
    }
    return r;
}

static cell lvalue_get(struct node *lv)
{
    switch (lv->type) {
    case N_VAR: case N_LOCAL: {
        struct var *v = scalar_var(lv);

        if (v->is_nf)
            split_record();
        return cell_dup(&v->val);
    }
    case N_INDEX: {
        struct var *v = array_var(lv->a);
        struct str *k = subscript(lv->b);
        struct elem *e = arr_find(v->arr, k, 1);

        str_unref(k);
        return cell_dup(&e->val);
    }
    default:
        return get_field(eval_num(lv->a));
    }
}

static double arith(int op, double a, double b)
{
    switch (op) {
    case N_ADD: return a + b;
    case N_SUB: return a - b;
    case N_MUL: return a * b;
    case N_DIV:
        if (b == 0)
            fatal("division by zero");
        return a / b;
    case N_MOD:
        if (b == 0)
            fatal("division by zero in %%");
        return fmod(a, b);
    default: return pow(a, b);
    }
}

/* ---- printf ---- */

static void fmt_append(struct buf *out, const char *spec, ...)
{
    char small[512];
    va_list ap;
    int n;

    va_start(ap, spec);
    n = vsnprintf(small, sizeof(small), spec, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t) n < sizeof(small)) {
        buf_add(out, small, (size_t) n);
    } else {
        char *big = xmalloc((size_t) n + 1);

        va_start(ap, spec);
        vsnprintf(big, (size_t) n + 1, spec, ap);
        va_end(ap);
        buf_add(out, big, (size_t) n);
        free(big);
    }
}

static struct str *format(struct str *fmt, struct node *args)
{
    struct buf out = { 0 };
    const char *p = fmt->s, *end = fmt->s + fmt->len;

    buf_add(&out, "", 0);
    while (p < end) {
        char spec[80];
        size_t sl = 0;
        char conv;

        if (*p != '%') {
            buf_addc(&out, *p++);
            continue;
        }
        if (p + 1 < end && p[1] == '%') {
            buf_addc(&out, '%');
            p += 2;
            continue;
        }
        spec[sl++] = *p++;
        while (p < end && strchr("-+ #0", *p) && sl < 10)
            spec[sl++] = *p++;
        if (p < end && *p == '*') {
            int w = args ? (int) eval_num(args) : 0;

            p++;
            if (args)
                args = args->next;
            sl += (size_t) snprintf(spec + sl, sizeof(spec) - sl, "%d", w);
        } else {
            while (p < end && isdigit((unsigned char) *p) && sl < 30)
                spec[sl++] = *p++;
        }
        if (p < end && *p == '.') {
            spec[sl++] = *p++;
            if (p < end && *p == '*') {
                int pr = args ? (int) eval_num(args) : 0;

                p++;
                if (args)
                    args = args->next;
                sl += (size_t) snprintf(spec + sl, sizeof(spec) - sl, "%d", pr < 0 ? 0 : pr);
            } else {
                while (p < end && isdigit((unsigned char) *p) && sl < 60)
                    spec[sl++] = *p++;
            }
        }
        while (p < end && strchr("hlLqjzt", *p))
            p++;
        if (p >= end) {
            buf_add(&out, spec, sl);
            break;
        }
        conv = *p++;
        switch (conv) {
        case 'd': case 'i': {
            double d = args ? eval_num(args) : 0;
            long long v = d != d ? 0 : d >= 9.2e18 ? LLONG_MAX : d <= -9.2e18 ? LLONG_MIN : (long long) d;

            memcpy(spec + sl, "lld", 4);
            fmt_append(&out, spec, v);
            break;
        }
        case 'o': case 'x': case 'X': case 'u': {
            double d = args ? eval_num(args) : 0;
            unsigned long long v = d < 0 ? (unsigned long long) (long long) d
                                 : d >= 1.8e19 ? ULLONG_MAX : (unsigned long long) d;

            spec[sl] = 'l';
            spec[sl + 1] = 'l';
            spec[sl + 2] = conv;
            spec[sl + 3] = '\0';
            fmt_append(&out, spec, v);
            break;
        }
        case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A':
            spec[sl] = conv;
            spec[sl + 1] = '\0';
            fmt_append(&out, spec, args ? eval_num(args) : 0.0);
            break;
        case 'c': case 's': {
            struct str *s;

            if (args == NULL) {
                s = str_ref(empty_str);
            } else if (conv == 'c') {
                cell c = eval(args);

                if (!(c.flags & (C_STR | C_UNINIT))) {
                    char ch = (char) (int) c.num;

                    s = str_new(&ch, 1);
                } else {
                    struct str *t = cell_str(&c);

                    s = str_new(t->s, t->len ? 1 : 0);
                    str_unref(t);
                }
                cell_free(&c);
            } else {
                s = eval_str(args);
            }
            if (conv == 'c' && s->len == 1 && s->s[0] == '\0') {
                /* a NUL character: %s can't print it, pad by hand */
                int w = atoi(spec + strspn(spec + 1, "-+ #0") + 1);

                if (strchr(spec, '-'))
                    buf_addc(&out, 0);
                for (int i = 1; i < w; i++)
                    buf_addc(&out, ' ');
                if (!strchr(spec, '-'))
                    buf_addc(&out, 0);
            } else {
                spec[sl] = 's';
                spec[sl + 1] = '\0';
                fmt_append(&out, spec, s->s);
            }
            str_unref(s);
            break;
        }
        default:
            /* unknown conversion: copy it verbatim */
            buf_add(&out, spec, sl);
            buf_addc(&out, conv);
            continue;
        }
        if (args)
            args = args->next;
    }
    return str_from_buf(&out);
}

/* ---- sub/gsub ---- */

static int substitute(struct node *args, int global)
{
    struct node *ren = args, *repn = args ? args->next : NULL, *target;
    struct str *hold, *rep, *src;
    regex_t *re;
    struct buf b = { 0 };
    size_t pos = 0;
    long prev_end = -1;
    int count = 0;
    cell c;

    if (ren == NULL || repn == NULL)
        fatal("sub/gsub: not enough arguments");
    target = repn->next;
    re = node_regex(ren, &hold);
    rep = eval_str(repn);
    if (target != NULL) {
        target = ungroup(target);
        if (!is_lvalue(target))
            fatal("sub/gsub: third argument is not a variable");
        c = lvalue_get(target);
    } else {
        c = get_field(0);
    }
    src = cell_str(&c);
    cell_free(&c);
    buf_add(&b, "", 0);
    while (pos <= src->len) {
        regmatch_t m;
        size_t so, eo;

        if (!re_exec(re, src->s, src->len, pos, &m))
            break;
        so = (size_t) m.rm_so;
        eo = (size_t) m.rm_eo;
        if (so == eo && (long) so == prev_end) {
            /* no empty match right after a match */
            if (so >= src->len)
                break;
            buf_addc(&b, src->s[so]);
            pos = so + 1;
            continue;
        }
        buf_add(&b, src->s + pos, so - pos);
        for (size_t i = 0; i < rep->len; i++) {
            if (rep->s[i] == '\\' && i + 1 < rep->len && (rep->s[i + 1] == '&' || rep->s[i + 1] == '\\'))
                buf_addc(&b, rep->s[++i]);
            else if (rep->s[i] == '&')
                buf_add(&b, src->s + so, eo - so);
            else
                buf_addc(&b, rep->s[i]);
        }
        count++;
        prev_end = (long) eo;
        if (so == eo) {
            if (so < src->len)
                buf_addc(&b, src->s[so]);
            pos = so + 1;
        } else {
            pos = eo;
        }
        if (!global)
            break;
    }
    if (count > 0) {
        if (pos < src->len)
            buf_add(&b, src->s + pos, src->len - pos);
        if (target != NULL) {
            cell r = assign(target, mk_str(str_from_buf(&b)));

            cell_free(&r);
        } else {
            set_field(0, mk_str(str_from_buf(&b)));
        }
    } else {
        free(b.s);
    }
    str_unref(src);
    str_unref(rep);
    str_unref(hold);
    return count;
}

/* ---- split ---- */

struct split_ctx {
    struct array *arr;
    int n;
};

static void split_add(void *ctx, const char *p, size_t n)
{
    struct split_ctx *sc = ctx;
    char key[32];
    struct elem *e;

    snprintf(key, sizeof(key), "%d", ++sc->n);
    e = arr_find_c(sc->arr, key, 1);
    cell_free(&e->val);
    e->val = mk_input(str_new(p, n));
}

static int do_split(struct node *args)
{
    struct node *sn = args, *an = args ? args->next : NULL, *fsn;
    struct str *s, *fs;
    struct var *v;
    struct split_ctx sc;
    int force_re = 0;

    if (sn == NULL || an == NULL)
        fatal("split: not enough arguments");
    fsn = an->next;
    an = ungroup(an);
    if (an->type != N_VAR && an->type != N_LOCAL)
        fatal("split: second argument is not an array");
    s = eval_str(sn);
    v = array_var(an);
    arr_clear(v->arr);
    sc.arr = v->arr;
    sc.n = 0;
    if (fsn == NULL) {
        fs = var_strval(v_FS);
    } else if (fsn->type == N_REGEX) {
        fs = str_ref(fsn->s);
        force_re = 1;
    } else {
        fs = eval_str(fsn);
    }
    split_into(s->s, s->len, fs, force_re, 0, split_add, &sc);
    str_unref(fs);
    str_unref(s);
    return sc.n;
}

static unsigned long long rand_state = 0x853c49e6748fea9bULL;
static double rand_seed;

static double next_random(void)
{
    rand_state = rand_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (double) (rand_state >> 11) / 9007199254740992.0;
}

static int nargs(struct node *a)
{
    int n = 0;

    for (; a != NULL; a = a->next)
        n++;
    return n;
}

static double str_len_of(struct node *a)
{
    struct str *s = eval_str(a);
    double l = (double) s->len;

    str_unref(s);
    return l;
}

static cell call_builtin(struct node *n)
{
    struct node *a = n->a;
    int na = nargs(a);

    switch (n->op) {
    case B_LENGTH:
        if (a == NULL) {
            cell c = get_field(0);
            struct str *s = cell_str(&c);
            double l = (double) s->len;

            str_unref(s);
            cell_free(&c);
            return mk_num(l);
        }
        {
            struct node *x = ungroup(a);

            if (x->type == N_VAR || x->type == N_LOCAL) {
                struct var *v = deref(node_var(x));

                if (v->type == V_ARRAY)
                    return mk_num((double) v->arr->n);
            }
            return mk_num(str_len_of(a));
        }
    case B_SUBSTR: {
        struct str *s, *r;
        double m, len, start, end;

        if (na < 2)
            fatal("substr: not enough arguments");
        s = eval_str(a);
        m = eval_num(a->next);
        len = (double) s->len;
        /* POSIX: characters from round(m) up to round(m + n), clipped */
        start = m != m ? 1 : floor(m + 0.5);
        if (na > 2) {
            double cnt = eval_num(a->next->next);

            end = (m != m || cnt != cnt) ? start : floor(m + 0.5) + floor(cnt + 0.5);
        } else {
            end = len + 1;
        }
        if (start < 1)
            start = 1;
        if (end > len + 1)
            end = len + 1;
        if (end <= start)
            r = str_ref(empty_str);
        else
            r = str_new(s->s + (size_t) start - 1, (size_t) (end - start));
        str_unref(s);
        return mk_str(r);
    }
    case B_INDEX: {
        struct str *s, *t;
        double r = 0;

        if (na < 2)
            fatal("index: not enough arguments");
        s = eval_str(a);
        t = eval_str(a->next);
        for (size_t i = 0; t->len > 0 && i + t->len <= s->len; i++) {
            if (memcmp(s->s + i, t->s, t->len) == 0) {
                r = (double) i + 1;
                break;
            }
        }
        str_unref(s);
        str_unref(t);
        return mk_num(r);
    }
    case B_SPLIT:
        return mk_num(do_split(a));
    case B_SUB:
        return mk_num(substitute(a, 0));
    case B_GSUB:
        return mk_num(substitute(a, 1));
    case B_MATCH: {
        struct str *s, *hold;
        regex_t *re;
        regmatch_t m;
        double start = 0, length = -1;

        if (na < 2)
            fatal("match: not enough arguments");
        s = eval_str(a);
        re = node_regex(a->next, &hold);
        if (re_exec(re, s->s, s->len, 0, &m)) {
            start = (double) m.rm_so + 1;
            length = (double) (m.rm_eo - m.rm_so);
        }
        set_var_cell(v_RSTART, mk_num(start));
        set_var_cell(v_RLENGTH, mk_num(length));
        str_unref(s);
        str_unref(hold);
        return mk_num(start);
    }
    case B_SPRINTF: {
        struct str *f, *r;

        if (a == NULL)
            fatal("sprintf: no format");
        f = eval_str(a);
        r = format(f, a->next);
        str_unref(f);
        return mk_str(r);
    }
    case B_SIN: return mk_num(sin(a ? eval_num(a) : 0));
    case B_COS: return mk_num(cos(a ? eval_num(a) : 0));
    case B_ATAN2: {
        double y, x;

        if (na < 2)
            fatal("atan2: not enough arguments");
        y = eval_num(a);
        x = eval_num(a->next);
        return mk_num(atan2(y, x));
    }
    case B_EXP: return mk_num(exp(a ? eval_num(a) : 0));
    case B_LOG: return mk_num(log(a ? eval_num(a) : 0));
    case B_SQRT: return mk_num(sqrt(a ? eval_num(a) : 0));
    case B_INT: {
        double d = a ? eval_num(a) : 0;

        return mk_num(d < 0 ? ceil(d) : floor(d));
    }
    case B_RAND:
        return mk_num(next_random());
    case B_SRAND: {
        double prev = rand_seed;

        rand_seed = a ? eval_num(a) : (double) time(NULL);
        rand_state = (unsigned long long) (long long) rand_seed * 0x9e3779b97f4a7c15ULL + 1;
        next_random();
        return mk_num(prev);
    }
    case B_TOLOWER: case B_TOUPPER: {
        struct str *s = a ? eval_str(a) : str_ref(empty_str), *r = str_new(s->s, s->len);

        for (size_t i = 0; i < r->len; i++)
            r->s[i] = (char) (n->op == B_TOLOWER ? tolower((unsigned char) r->s[i])
                                                 : toupper((unsigned char) r->s[i]));
        str_unref(s);
        return mk_str(r);
    }
    case B_SYSTEM: {
        struct str *s = a ? eval_str(a) : str_ref(empty_str);
        int st;

        flush_all();
        st = system(s->s);
        str_unref(s);
        if (st == -1)
            return mk_num(-1);
        return mk_num(WIFEXITED(st) ? WEXITSTATUS(st) : 256 + WTERMSIG(st));
    }
    case B_CLOSE: {
        struct str *s = a ? eval_str(a) : str_ref(empty_str);
        int r = close_named(s->s);

        str_unref(s);
        return mk_num(r);
    }
    case B_FFLUSH: {
        struct str *s;
        int r = -1;

        if (a == NULL) {
            flush_all();
            return mk_num(0);
        }
        s = eval_str(a);
        if (strcmp(s->s, "/dev/stdout") == 0) {
            fflush(stdout);
            r = 0;
        } else if (strcmp(s->s, "/dev/stderr") == 0) {
            fflush(stderr);
            r = 0;
        }
        for (struct stream *x = streams; x != NULL; x = x->next) {
            if (strcmp(x->name, s->s) == 0 && (x->type == ST_OUT_FILE || x->type == ST_OUT_CMD)) {
                fflush(x->fp);
                r = 0;
            }
        }
        str_unref(s);
        return mk_num(r);
    }
    }
    return mk_uninit();
}

static int call_depth;

static void free_frame(struct frame *fr)
{
    for (int i = 0; i < fr->nlocals; i++) {
        struct var *l = &fr->locals[i];

        if (l->ref != NULL)
            continue;
        cell_free(&l->val);
        if (l->type == V_ARRAY)
            arr_free(l->arr);
    }
    free(fr->locals);
}

/* Calls a user function; a next/nextfile/exit inside sets pending_jump */
static cell call_func(struct node *n)
{
    struct func *f = n->fn;
    struct frame fr, *saved = frame;
    struct node *a = n->a;
    int na = nargs(a), rc;
    cell r;

    if (f == NULL) {
        f = n->fn = find_func(n->fname, 0);
        if (f == NULL || !f->defined)
            fatal("calling undefined function %s", n->fname);
    }
    if (na > f->nparams)
        fatal("function %s called with %d args, accepts only %d", f->name, na, f->nparams);
    if (++call_depth > 2000)
        fatal("function call nesting too deep");
    fr.nlocals = f->nparams;
    fr.locals = xcalloc((size_t) f->nparams, sizeof(struct var));
    for (int i = 0; i < f->nparams; i++) {
        struct var *l = &fr.locals[i];

        l->name = f->params[i];
        l->val = mk_uninit();
        l->type = V_UNSET;
        if (a == NULL)
            continue;
        {
            struct node *x = ungroup(a);
            struct var *v = NULL;

            if (x->type == N_VAR || x->type == N_LOCAL)
                v = deref(node_var(x));
            if (v != NULL && (v->type == V_ARRAY || v->type == V_UNSET)) {
                l->ref = v;     /* arrays (and untyped names) by reference */
            } else {
                l->type = V_SCALAR;
                l->val = eval(a);
            }
        }
        a = a->next;
    }
    frame = &fr;
    rc = exec_list(f->body->a);
    frame = saved;
    free_frame(&fr);
    call_depth--;
    r = retval;
    retval = mk_uninit();
    if (rc == R_NEXT || rc == R_NEXTFILE || rc == R_EXIT)
        pending_jump = rc;
    return r;
}

static int do_getline(struct node *n)
{
    struct str *rec, *name;
    struct stream *s;
    int type;

    if (n->op == G_MAIN) {
        if (!next_main_record(&rec))
            return 0;
        if (n->a == NULL) {
            set_record(rec);
        } else {
            cell r = assign(n->a, mk_input(rec));

            cell_free(&r);
        }
        return 1;
    }
    name = eval_str(n->b);
    type = n->op == G_FILE ? ST_IN_FILE : ST_IN_CMD;
    for (s = streams; s != NULL; s = s->next)
        if (s->type == type && strcmp(s->name, name->s) == 0)
            break;
    if (s == NULL) {
        FILE *fp;

        if (type == ST_IN_CMD) {
            flush_all();
            fp = popen(name->s, "r");
        } else if (strcmp(name->s, "-") == 0 || strcmp(name->s, "/dev/stdin") == 0) {
            fp = stdin;
        } else {
            fp = fopen(name->s, "r");
        }
        if (fp == NULL) {
            str_unref(name);
            return -1;
        }
        s = xcalloc(1, sizeof(*s));
        s->name = xstrdup(name->s);
        s->type = type;
        s->fp = fp;
        s->next = streams;
        streams = s;
    }
    str_unref(name);
    rec = read_record(s->fp, s);
    if (rec == NULL)
        return 0;
    if (type == ST_IN_CMD)
        incr_var(v_NR);
    if (n->a == NULL) {
        set_record(rec);
    } else {
        cell r = assign(n->a, mk_input(rec));

        cell_free(&r);
    }
    return 1;
}

static cell eval(struct node *n)
{
    switch (n->type) {
    case N_NUM:
        return mk_num(n->num);
    case N_STR:
        return mk_str(str_ref(n->s));
    case N_REGEX: {
        cell c = get_field(0);
        struct str *s = cell_str(&c);
        int m = re_exec(n->re, s->s, s->len, 0, NULL);

        str_unref(s);
        cell_free(&c);
        return mk_num(m);
    }
    case N_GROUP:
        if (n->a->next != NULL)
            fatal("a parenthesized list is only valid before in");
        return eval(n->a);
    case N_VAR: case N_LOCAL: case N_INDEX: case N_FIELD:
        return lvalue_get(n);
    case N_ASSIGN:
        if (n->op == 0)
            return assign(n->a, eval(n->b));
        {
            double rhs = eval_num(n->b);
            cell cur = lvalue_get(n->a);
            double v = arith(n->op, cell_num(&cur), rhs);

            cell_free(&cur);
            return assign(n->a, mk_num(v));
        }
    case N_COND:
        return eval_true(n->a) ? eval(n->b) : eval(n->c);
    case N_OR:
        return mk_num(eval_true(n->a) || eval_true(n->b));
    case N_AND:
        return mk_num(eval_true(n->a) && eval_true(n->b));
    case N_IN: {
        struct str *k = n->a->type == N_GROUP ? subscript(n->a->a) : subscript(n->a);
        struct var *v = array_var(n->b);
        int found = arr_find(v->arr, k, 0) != NULL;

        str_unref(k);
        return mk_num(found);
    }
    case N_MATCH:
        return mk_num(match_node(n->a, n->b));
    case N_NOMATCH:
        return mk_num(!match_node(n->a, n->b));
    case N_LT: case N_LE: case N_NE: case N_EQ: case N_GT: case N_GE: {
        cell a = eval(n->a), b = eval(n->b);
        int c = compare(&a, &b), r;

        cell_free(&a);
        cell_free(&b);
        switch (n->type) {
        case N_LT: r = c < 0; break;
        case N_LE: r = c <= 0; break;
        case N_NE: r = c != 0; break;
        case N_EQ: r = c == 0; break;
        case N_GT: r = c > 0; break;
        default: r = c >= 0; break;
        }
        return mk_num(r);
    }
    case N_CONCAT: {
        struct str *a = eval_str(n->a), *b = eval_str(n->b), *r = xmalloc(sizeof(*r) + a->len + b->len + 1);

        r->ref = 1;
        r->len = a->len + b->len;
        memcpy(r->s, a->s, a->len);
        memcpy(r->s + a->len, b->s, b->len);
        r->s[r->len] = '\0';
        str_unref(a);
        str_unref(b);
        return mk_str(r);
    }
    case N_ADD: case N_SUB: case N_MUL: case N_DIV: case N_MOD: case N_POW: {
        double a = eval_num(n->a), b = eval_num(n->b);

        return mk_num(arith(n->type, a, b));
    }
    case N_NOT:
        return mk_num(!eval_true(n->a));
    case N_NEG:
        return mk_num(-eval_num(n->a));
    case N_PLUS:
        return mk_num(eval_num(n->a));
    case N_PREINC: case N_PREDEC: case N_POSTINC: case N_POSTDEC: {
        cell cur = lvalue_get(n->a);
        double v = cell_num(&cur);
        double nv = v + ((n->type == N_PREINC || n->type == N_POSTINC) ? 1 : -1);
        cell r;

        cell_free(&cur);
        r = assign(n->a, mk_num(nv));
        if (n->type == N_POSTINC || n->type == N_POSTDEC) {
            cell_free(&r);
            return mk_num(v);
        }
        return r;
    }
    case N_CALL:
        return call_func(n);
    case N_BUILTIN:
        return call_builtin(n);
    case N_GETLINE:
        return mk_num(do_getline(n));
    }
    fatal("internal error: bad expression node %d", n->type);
}

static void print_cell(FILE *fp, const cell *c)
{
    struct str *s;

    if (!(c->flags & (C_STR | C_UNINIT))) {
        struct str *f = var_strval(v_OFMT);

        s = num_to_str(c->num, f->s);
        str_unref(f);
    } else {
        s = cell_str(c);
    }
    fwrite(s->s, 1, s->len, fp);
    str_unref(s);
}

static void print_var(FILE *fp, struct var *v)
{
    struct str *s = var_strval(v);

    fwrite(s->s, 1, s->len, fp);
    str_unref(s);
}

static int exec_list(struct node *n)
{
    for (; n != NULL; n = n->next) {
        int r = exec_stmt(n);

        if (r != R_NORMAL)
            return r;
    }
    return R_NORMAL;
}

#define CHECK_JUMP() do { if (pending_jump) { int j_ = pending_jump; pending_jump = 0; return j_; } } while (0)

static int exec_print(struct node *n)
{
    FILE *fp = stdout;

    if (n->b != NULL) {
        struct str *name = eval_str(n->b);

        fp = out_stream(name, n->op);
        str_unref(name);
    }
    if (n->type == S_PRINT) {
        if (n->a == NULL) {
            cell c = get_field(0);

            print_cell(fp, &c);
            cell_free(&c);
        } else {
            for (struct node *a = n->a; a != NULL; a = a->next) {
                cell c = eval(a);

                if (a != n->a)
                    print_var(fp, v_OFS);
                print_cell(fp, &c);
                cell_free(&c);
            }
        }
        print_var(fp, v_ORS);
    } else {
        struct str *f = eval_str(n->a), *r = format(f, n->a->next);

        fwrite(r->s, 1, r->len, fp);
        str_unref(f);
        str_unref(r);
    }
    if (ferror(fp))
        fatal("write error: %s", strerror(errno));
    if (fp == stderr)
        fflush(fp);
    return R_NORMAL;
}

static int exec_stmt(struct node *n)
{
    int r;

    switch (n->type) {
    case S_EXPR: {
        cell c = eval(n->a);

        cell_free(&c);
        CHECK_JUMP();
        return R_NORMAL;
    }
    case S_PRINT: case S_PRINTF:
        exec_print(n);
        CHECK_JUMP();
        return R_NORMAL;
    case S_IF: {
        int t = eval_true(n->a);

        CHECK_JUMP();
        if (t)
            return exec_stmt(n->b);
        return n->c ? exec_stmt(n->c) : R_NORMAL;
    }
    case S_WHILE:
        for (;;) {
            int t = eval_true(n->a);

            CHECK_JUMP();
            if (!t)
                break;
            r = exec_stmt(n->b);
            if (r == R_BREAK)
                break;
            if (r != R_NORMAL && r != R_CONTINUE)
                return r;
        }
        return R_NORMAL;
    case S_DO:
        for (;;) {
            int t;

            r = exec_stmt(n->b);
            if (r == R_BREAK)
                break;
            if (r != R_NORMAL && r != R_CONTINUE)
                return r;
            t = eval_true(n->a);
            CHECK_JUMP();
            if (!t)
                break;
        }
        return R_NORMAL;
    case S_FOR:
        if (n->a && (r = exec_stmt(n->a)) != R_NORMAL)
            return r;
        for (;;) {
            if (n->b) {
                int t = eval_true(n->b);

                CHECK_JUMP();
                if (!t)
                    break;
            }
            r = exec_stmt(n->d);
            if (r == R_BREAK)
                break;
            if (r != R_NORMAL && r != R_CONTINUE)
                return r;
            if (n->c && (r = exec_stmt(n->c)) != R_NORMAL)
                return r;
        }
        return R_NORMAL;
    case S_FORIN: {
        struct var *v = array_var(n->b);
        struct str **keys = xmalloc((v->arr->n + 1) * sizeof(*keys));
        size_t cnt = 0;
        int rc = R_NORMAL;

        /* iterate over a snapshot of the keys: the body may delete */
        for (struct elem *e = v->arr->first; e != NULL; e = e->next)
            keys[cnt++] = str_ref(e->key);
        for (size_t i = 0; i < cnt; i++) {
            cell c;

            if (arr_find(v->arr, keys[i], 0) == NULL)
                continue;
            c = assign(n->a, mk_input(str_ref(keys[i])));
            cell_free(&c);
            r = exec_stmt(n->c);
            if (r == R_BREAK)
                break;
            if (r != R_NORMAL && r != R_CONTINUE) {
                rc = r;
                break;
            }
        }
        for (size_t i = 0; i < cnt; i++)
            str_unref(keys[i]);
        free(keys);
        return rc;
    }
    case S_BLOCK:
        return exec_list(n->a);
    case S_NEXT:
        return R_NEXT;
    case S_NEXTFILE:
        return R_NEXTFILE;
    case S_EXIT:
        if (n->a)
            exit_code = (int) eval_num(n->a);
        pending_jump = 0;
        return R_EXIT;
    case S_RETURN:
        cell_free(&retval);
        retval = n->a ? eval(n->a) : mk_uninit();
        CHECK_JUMP();
        return R_RETURN;
    case S_BREAK:
        return R_BREAK;
    case S_CONTINUE:
        return R_CONTINUE;
    case S_DELETE: {
        struct var *v = array_var(n->a);
        struct str *k = subscript(n->b);

        arr_delete(v->arr, k);
        str_unref(k);
        CHECK_JUMP();
        return R_NORMAL;
    }
    case S_DELETE_ALL:
        arr_clear(array_var(n->a)->arr);
        return R_NORMAL;
    }
    fatal("internal error: bad statement node %d", n->type);
}

/* ---- top level ---- */

static int run_actions(struct node *list)
{
    for (struct node *b = list; b != NULL; b = b->next) {
        int r = exec_stmt(b);

        if (r == R_EXIT)
            return R_EXIT;
        if (r == R_NEXT || r == R_NEXTFILE)
            fatal("next used in BEGIN or END");
    }
    return R_NORMAL;
}

/* Evaluates a pattern; an exit inside a function in it is honored */
static int pattern_true(struct node *p, int *jump)
{
    int t = eval_true(p);

    if (pending_jump) {
        *jump = pending_jump;
        pending_jump = 0;
    }
    return t;
}

static int match_rule(struct rule *r, int *jump)
{
    if (r->pat1 == NULL)
        return 1;
    if (r->pat2 == NULL)
        return pattern_true(r->pat1, jump);
    if (!r->in_range) {
        if (!pattern_true(r->pat1, jump))
            return 0;
        r->in_range = !pattern_true(r->pat2, jump);
        return 1;
    }
    if (pattern_true(r->pat2, jump))
        r->in_range = 0;
    return 1;
}

static void usage(void)
{
    fprintf(stderr, "usage: awk [-F fs][-v var=value][prog | -f progfile][file ...]\n");
    exit(2);
}

static struct var *init_special(const char *name, cell val)
{
    struct var *v = lookup_global(name, 1);

    v->type = V_SCALAR;
    v->val = val;
    return v;
}

static void read_prog_file(struct buf *prog, const char *path)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
    char tmp[4096];
    size_t n;

    if (f == NULL)
        fatal("can't open file %s: %s", path, strerror(errno));
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0)
        buf_add(prog, tmp, n);
    buf_addc(prog, '\n');
    if (f != stdin)
        fclose(f);
}

int main(int argc, char **argv)
{
    struct buf prog = { 0 };
    int have_prog = 0, i;
    char **assigns = xmalloc((size_t) argc * sizeof(*assigns));
    int nassigns = 0;
    const char *fs_opt = NULL;

    empty_str = str_c("");
    record = mk_str(str_ref(empty_str));
    retval = mk_uninit();

    v_NF = init_special("NF", mk_num(0));
    v_NF->is_nf = 1;
    v_FS = init_special("FS", mk_str(str_c(" ")));
    v_RS = init_special("RS", mk_str(str_c("\n")));
    v_OFS = init_special("OFS", mk_str(str_c(" ")));
    v_ORS = init_special("ORS", mk_str(str_c("\n")));
    v_NR = init_special("NR", mk_num(0));
    v_FNR = init_special("FNR", mk_num(0));
    v_SUBSEP = init_special("SUBSEP", mk_str(str_c("\034")));
    v_CONVFMT = init_special("CONVFMT", mk_str(str_c("%.6g")));
    v_OFMT = init_special("OFMT", mk_str(str_c("%.6g")));
    v_RSTART = init_special("RSTART", mk_num(0));
    v_RLENGTH = init_special("RLENGTH", mk_num(-1));
    v_FILENAME = init_special("FILENAME", mk_uninit());
    v_ARGC = init_special("ARGC", mk_num(0));
    v_ARGV = lookup_global("ARGV", 1);
    v_ENVIRON = lookup_global("ENVIRON", 1);

    /* options; getopt would permute the program's own arguments */
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *val;

        if (a[0] != '-' || a[1] == '\0')
            break;
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "--version") == 0) {
            puts("awk (butos) 1.0");
            return 0;
        }
        if (a[1] != 'F' && a[1] != 'v' && a[1] != 'f') {
            fprintf(stderr, "%s: unknown option %s\n", progname, a);
            usage();
        }
        val = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : NULL);
        if (val == NULL)
            usage();
        if (a[1] == 'F') {
            fs_opt = val;
        } else if (a[1] == 'v') {
            if (!is_assignment_operand(val))
                fatal("invalid -v argument: %s", val);
            assigns[nassigns++] = (char *) val;
        } else {
            read_prog_file(&prog, val);
            have_prog = 1;
        }
    }
    if (!have_prog) {
        if (i >= argc)
            usage();
        buf_adds(&prog, argv[i]);
        i++;
    }
    buf_add(&prog, "", 0);

    /* ARGV, ARGC, ENVIRON */
    v_ARGV->type = V_ARRAY;
    v_ARGV->arr = arr_new();
    arr_find_c(v_ARGV->arr, "0", 1)->val = mk_str(str_c("awk"));
    for (int j = i; j < argc; j++) {
        char key[32];

        snprintf(key, sizeof(key), "%d", j - i + 1);
        arr_find_c(v_ARGV->arr, key, 1)->val = mk_input(str_c(argv[j]));
    }
    set_var_cell(v_ARGC, mk_num(argc - i + 1));
    v_ENVIRON->type = V_ARRAY;
    v_ENVIRON->arr = arr_new();
    for (char **e = environ; e != NULL && *e != NULL; e++) {
        const char *eq = strchr(*e, '=');
        struct str *k;
        struct elem *el;

        if (eq == NULL)
            continue;
        k = str_new(*e, (size_t) (eq - *e));
        el = arr_find(v_ENVIRON->arr, k, 1);
        str_unref(k);
        cell_free(&el->val);
        el->val = mk_input(str_c(eq + 1));
    }
    if (fs_opt != NULL) {
        if (strcmp(fs_opt, "t") == 0)
            set_var_cell(v_FS, mk_str(str_c("\t")));
        else
            set_var_cell(v_FS, mk_str(process_escapes(fs_opt)));
    }
    for (int k = 0; k < nassigns; k++)
        command_assignment(assigns[k]);

    parse_program(prog.s);

    if (run_actions(begin_actions) != R_EXIT && (rules != NULL || end_actions != NULL)) {
        struct str *rec;
        int exiting = 0;

        while (!exiting && next_main_record(&rec)) {
            set_record(rec);
            for (struct rule *r = rules; r != NULL; r = r->next) {
                int jump = 0, rc = R_NORMAL;

                if (!match_rule(r, &jump)) {
                    rc = jump;
                } else if (jump) {
                    rc = jump;
                } else if (r->action == NULL) {
                    cell c = get_field(0);

                    print_cell(stdout, &c);
                    print_var(stdout, v_ORS);
                    cell_free(&c);
                } else {
                    rc = exec_stmt(r->action);
                }
                if (rc == R_NEXT)
                    break;
                if (rc == R_NEXTFILE) {
                    close_main();
                    break;
                }
                if (rc == R_EXIT) {
                    exiting = 1;
                    break;
                }
            }
        }
        run_actions(end_actions);
    } else if (end_actions != NULL) {
        /* exit in BEGIN still runs the END actions */
        run_actions(end_actions);
    }
    close_all();
    if (ferror(stdout))
        return 2;
    return exit_code;
}
