/* make: memory, string buffers, word lists and diagnostics */
#include "make.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *progname = "make";
int makelevel;
struct loc *cur_loc;

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", progname);
        exit(2);
    }
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL) {
        fprintf(stderr, "%s: out of memory\n", progname);
        exit(2);
    }
    return p;
}

char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);

    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *xstrdup(const char *s)
{
    return xstrndup(s, strlen(s));
}

/* Locations keep file names forever: a small list of unique strings */
const char *intern(const char *s)
{
    static struct words names;

    for (int i = 0; i < names.n; i++)
        if (strcmp(names.w[i], s) == 0)
            return names.w[i];
    words_add(&names, s);
    return names.w[names.n - 1];
}

void buf_init(struct buf *b)
{
    b->s = NULL;
    b->len = b->cap = 0;
}

static void buf_grow(struct buf *b, size_t extra)
{
    if (b->len + extra + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 64;

        while (cap < b->len + extra + 1)
            cap *= 2;
        b->s = xrealloc(b->s, cap);
        b->cap = cap;
    }
}

void buf_addn(struct buf *b, const char *s, size_t n)
{
    buf_grow(b, n);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

void buf_adds(struct buf *b, const char *s)
{
    buf_addn(b, s, strlen(s));
}

void buf_addc(struct buf *b, char c)
{
    buf_grow(b, 1);
    b->s[b->len++] = c;
    b->s[b->len] = '\0';
}

void buf_addword(struct buf *b, const char *s, size_t n)
{
    if (b->len > 0)
        buf_addc(b, ' ');
    buf_addn(b, s, n);
}

char *buf_take(struct buf *b)
{
    char *s = b->s ? b->s : xstrdup("");

    buf_init(b);
    return s;
}

void buf_free(struct buf *b)
{
    free(b->s);
    buf_init(b);
}

int is_ws(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

const char *next_word(const char **p, size_t *len)
{
    const char *s = *p, *start;

    while (is_ws((unsigned char) *s))
        s++;
    if (*s == '\0') {
        *p = s;
        return NULL;
    }
    start = s;
    while (*s && !is_ws((unsigned char) *s))
        s++;
    *len = (size_t) (s - start);
    *p = s;
    return start;
}

char *trim(const char *s)
{
    size_t n;

    while (is_ws((unsigned char) *s))
        s++;
    n = strlen(s);
    while (n > 0 && is_ws((unsigned char) s[n - 1]))
        n--;
    return xstrndup(s, n);
}

char *collapse(const char *s)
{
    struct buf b;
    const char *w;
    size_t n;

    buf_init(&b);
    while ((w = next_word(&s, &n)) != NULL)
        buf_addword(&b, w, n);
    return buf_take(&b);
}

void words_add(struct words *ws, const char *s)
{
    if (ws->n + 1 >= ws->cap) {
        ws->cap = ws->cap ? ws->cap * 2 : 8;
        ws->w = xrealloc(ws->w, sizeof(char *) * (size_t) ws->cap);
    }
    ws->w[ws->n++] = xstrdup(s);
    ws->w[ws->n] = NULL;
}

void words_split(struct words *ws, const char *s)
{
    const char *w;
    size_t n;

    while ((w = next_word(&s, &n)) != NULL) {
        char *t = xstrndup(w, n);

        words_add(ws, t);
        free(t);
    }
}

void words_free(struct words *ws)
{
    for (int i = 0; i < ws->n; i++)
        free(ws->w[i]);
    free(ws->w);
    ws->w = NULL;
    ws->n = ws->cap = 0;
}

void msg_prefix(void)
{
    if (makelevel > 0)
        fprintf(stderr, "%s[%d]: ", progname, makelevel);
    else
        fprintf(stderr, "%s: ", progname);
}

static void vmessage(const struct loc *l, const char *kind, const char *fmt, va_list ap)
{
    fflush(stdout);
    if (l != NULL && l->file != NULL)
        fprintf(stderr, "%s:%d: ", l->file, l->line);
    else
        msg_prefix();
    fputs(kind, stderr);
    vfprintf(stderr, fmt, ap);
}

void die_exit(int status)
{
    fflush(stdout);
    fflush(stderr);
    exit(status);
}

void fatal(const struct loc *l, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vmessage(l, "*** ", fmt, ap);
    va_end(ap);
    fputs(".  Stop.\n", stderr);
    die_exit(2);
}

void error(const struct loc *l, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vmessage(l, "*** ", fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void warning(const struct loc *l, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vmessage(l, "warning: ", fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
