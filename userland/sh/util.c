/* Memory helpers, growable strings, arenas, buffered output, error reporting */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

static void nomem(void)
{
    static const char msg[] = "sh: out of memory\n";

    (void) !write(2, msg, sizeof(msg) - 1);
    _exit(2);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL)
        nomem();
    return p;
}

void *xzalloc(size_t n)
{
    void *p = xmalloc(n);

    memset(p, 0, n);
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL)
        nomem();
    return p;
}

char *xstrdup(const char *s)
{
    return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);

    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* ------------------------------------------------------------------ arena */

struct ablock {
    struct ablock *next;
    size_t used, size;
    /* data follows, 16-byte aligned */
};

struct arena {
    struct ablock *head;
};

#define ABLOCK_HDR  ((sizeof(struct ablock) + 15) & ~(size_t) 15)

struct arena *arena_new(void)
{
    return xzalloc(sizeof(struct arena));
}

void arena_free(struct arena *a)
{
    struct ablock *b, *next;

    if (a == NULL)
        return;
    for (b = a->head; b != NULL; b = next) {
        next = b->next;
        free(b);
    }
    free(a);
}

void *aalloc(struct arena *a, size_t n)
{
    struct ablock *b = a->head;
    void *p;

    n = (n + 7) & ~(size_t) 7;
    if (b == NULL || b->size - b->used < n) {
        size_t size = n > 4000 ? n : 4000;

        b = xmalloc(ABLOCK_HDR + size);
        b->size = size;
        b->used = 0;
        b->next = a->head;
        a->head = b;
    }
    p = (char *) b + ABLOCK_HDR + b->used;
    b->used += n;
    memset(p, 0, n);
    return p;
}

char *astrndup(struct arena *a, const char *s, size_t n)
{
    char *p = aalloc(a, n + 1);

    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *astrdup(struct arena *a, const char *s)
{
    return astrndup(a, s, strlen(s));
}

/* ------------------------------------------------------------------ str */

void str_init(struct str *s)
{
    s->s = NULL;
    s->len = s->cap = 0;
}

static void str_grow(struct str *s, size_t extra)
{
    if (s->len + extra + 1 > s->cap) {
        size_t cap = s->cap ? s->cap : 32;

        while (cap < s->len + extra + 1)
            cap *= 2;
        s->s = xrealloc(s->s, cap);
        s->cap = cap;
    }
}

void str_addc(struct str *s, int c)
{
    str_grow(s, 1);
    s->s[s->len++] = (char) c;
}

void str_addn(struct str *s, const char *p, size_t n)
{
    str_grow(s, n);
    memcpy(s->s + s->len, p, n);
    s->len += n;
}

void str_adds(struct str *s, const char *p)
{
    str_addn(s, p, strlen(p));
}

void str_fmt(struct str *s, const char *fmt, ...)
{
    va_list ap, ap2;
    int n;

    va_start(ap, fmt);
    va_copy(ap2, ap);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        str_grow(s, (size_t) n);
        vsnprintf(s->s + s->len, (size_t) n + 1, fmt, ap2);
        s->len += (size_t) n;
    }
    va_end(ap2);
}

char *str_cstr(struct str *s)
{
    str_grow(s, 0);
    s->s[s->len] = '\0';
    return s->s;
}

char *str_release(struct str *s)
{
    char *p = str_cstr(s);

    str_init(s);
    return p;
}

void str_free(struct str *s)
{
    free(s->s);
    str_init(s);
}

/* ------------------------------------------------------------------ strv */

void strv_init(struct strv *v)
{
    v->v = NULL;
    v->n = v->cap = 0;
}

void strv_add(struct strv *v, char *s)
{
    if (v->n + 2 > v->cap) {
        v->cap = v->cap ? v->cap * 2 : 8;
        v->v = xrealloc(v->v, (size_t) v->cap * sizeof(char *));
    }
    v->v[v->n++] = s;
    v->v[v->n] = NULL;
}

char **strv_finish(struct strv *v)
{
    char **r;

    if (v->v == NULL)
        strv_add(v, NULL), v->n = 0;
    r = v->v;
    strv_init(v);
    return r;
}

void strv_free(struct strv *v)
{
    for (int i = 0; i < v->n; i++)
        free(v->v[i]);
    free(v->v);
    strv_init(v);
}

void free_argv(char **v)
{
    if (v == NULL)
        return;
    for (char **p = v; *p != NULL; p++)
        free(*p);
    free(v);
}

/* ------------------------------------------------------------------ output */

struct outbuf out1 = { 1, 0, { 0 } };
struct outbuf out2 = { 2, 0, { 0 } };

int outflush(struct outbuf *o)
{
    int off = 0, err = 0;

    while (off < o->len) {
        ssize_t n = write(o->fd, o->buf + off, (size_t) (o->len - off));

        if (n < 0) {
            if (errno == EINTR)
                continue;
            err = -1;
            break;
        }
        off += (int) n;
    }
    o->len = 0;
    return err;
}

void flushall(void)
{
    outflush(&out1);
    outflush(&out2);
}

void outn(struct outbuf *o, const char *s, size_t n)
{
    while (n > 0) {
        size_t room = sizeof(o->buf) - (size_t) o->len;

        if (room == 0) {
            outflush(o);
            continue;
        }
        if (room > n)
            room = n;
        memcpy(o->buf + o->len, s, room);
        o->len += (int) room;
        s += room;
        n -= room;
    }
    if (o == &out2)
        outflush(o);
}

void outc(struct outbuf *o, int c)
{
    char ch = (char) c;

    outn(o, &ch, 1);
}

void outs(struct outbuf *o, const char *s)
{
    outn(o, s, strlen(s));
}

void voutfmt(struct outbuf *o, const char *fmt, va_list ap)
{
    char small[256];
    va_list ap2;
    int n;

    va_copy(ap2, ap);
    n = vsnprintf(small, sizeof(small), fmt, ap);
    if (n < 0) {
        va_end(ap2);
        return;
    }
    if ((size_t) n < sizeof(small)) {
        outn(o, small, (size_t) n);
    } else {
        char *big = xmalloc((size_t) n + 1);

        vsnprintf(big, (size_t) n + 1, fmt, ap2);
        outn(o, big, (size_t) n);
        free(big);
    }
    va_end(ap2);
}

void outfmt(struct outbuf *o, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    voutfmt(o, fmt, ap);
    va_end(ap);
}

/* Writes s so that the shell reads it back as the same word */
void outquoted(struct outbuf *o, const char *s)
{
    int plain = *s != '\0';

    for (const char *p = s; *p; p++) {
        if (!(is_name_char((unsigned char) *p) || strchr("/.,:-+@%^", *p) != NULL))
            plain = 0;
    }
    if (plain) {
        outs(o, s);
        return;
    }
    outc(o, '\'');
    for (const char *p = s; *p; p++) {
        if (*p == '\'')
            outs(o, "'\\''");
        else
            outc(o, *p);
    }
    outc(o, '\'');
}

static void vwarn(const char *fmt, va_list ap)
{
    outflush(&out1);
    if (script_name != NULL)
        outfmt(&out2, "%s: line %d: ", script_name, cur_lineno);
    else
        outs(&out2, SH_NAME ": ");
    voutfmt(&out2, fmt, ap);
    outc(&out2, '\n');
}

void sh_warn(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vwarn(fmt, ap);
    va_end(ap);
}

void sh_error(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vwarn(fmt, ap);
    va_end(ap);
    sh_abort(2);
}
