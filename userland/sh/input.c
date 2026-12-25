/* Input sources of the parser: strings, files, the terminal, aliases */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

#define FD_BUFSIZE 4096

struct source *source_string(const char *s, size_t len)
{
    struct source *src = xzalloc(sizeof(*src));

    src->type = SRC_STRING;
    src->owned = xstrndup(s, len);
    src->s = src->owned;
    src->len = len;
    src->lineno = 1;
    return src;
}

struct source *source_fd(int fd, int unbuffered)
{
    struct source *src = xzalloc(sizeof(*src));

    src->type = SRC_FD;
    src->fd = fd;
    src->unbuffered = unbuffered;
    src->buf = xmalloc(FD_BUFSIZE);
    src->lineno = 1;
    return src;
}

struct source *source_tty(void)
{
    struct source *src = xzalloc(sizeof(*src));

    src->type = SRC_TTY;
    src->lineno = 1;
    return src;
}

void source_free(struct source *s)
{
    if (s == NULL)
        return;
    if (s->alias != NULL)
        s->alias->busy = 0;
    free(s->owned);
    free(s->buf);
    free(s);
}

void parser_init(struct parser *p, struct source *src)
{
    memset(p, 0, sizeof(*p));
    p->src = src;
    p->arena = arena_new();
    p->prompt = 1;
    p->heredocs_tail = &p->heredocs;
}

/* Frees the arena and any alias sources still stacked (not the base source) */
void parser_done(struct parser *p)
{
    while (p->src != NULL && p->src->type == SRC_ALIAS) {
        struct source *s = p->src;

        p->src = s->prev;
        source_free(s);
    }
    arena_free(p->arena);
    p->arena = NULL;
}

/* Gets the next terminal line through the line editor */
static int tty_fill(struct parser *p, struct source *s)
{
    const char *ps = getvar(p->prompt == 1 ? "PS1" : "PS2");
    char *prompt, *line;

    if (s->eof)
        return 0;
    prompt = prompt_expand(ps != NULL ? ps : "");
    line = lineedit_read(prompt);
    free(prompt);
    p->prompt = 2;
    if (line == NULL) {
        s->eof = 1;
        return 0;
    }
    if (lineedit_interrupted) {
        free(line);
        /* Ctrl+C: drop the command being typed */
        if (p->err != NULL)
            longjmp(*p->err, 2);
        line = xstrdup("\n");
    }
    if (line[0] != '\0' && line[0] != '\n')
        history_add(line);
    free(s->owned);
    s->owned = line;
    s->s = line;
    s->len = strlen(line);
    s->pos = 0;
    return 1;
}

int pgetc(struct parser *p)
{
    struct source *s;
    int c;

    for (;;) {
        s = p->src;
        if (s->nunget > 0) {
            c = s->unget[--s->nunget];
            break;
        }
        switch (s->type) {
        case SRC_STRING:
        case SRC_ALIAS:
            if (s->pos < s->len) {
                c = (unsigned char) s->s[s->pos++];
                goto fresh;
            }
            if (s->type == SRC_ALIAS) {
                /* End of an alias: back to the outer source, the alias
                   text acts as if followed by a blank */
                p->src = s->prev;
                source_free(s);
                c = ' ';
                goto done;
            }
            return EOF;
        case SRC_FD:
            if (s->bpos >= s->blen) {
                ssize_t n;

                if (s->eof)
                    return EOF;
                do {
                    n = read(s->fd, s->buf, s->unbuffered ? 1 : FD_BUFSIZE);
                } while (n < 0 && errno == EINTR);
                if (n <= 0) {
                    s->eof = 1;
                    return EOF;
                }
                s->bpos = 0;
                s->blen = (size_t) n;
            }
            c = (unsigned char) s->buf[s->bpos++];
            goto fresh;
        case SRC_TTY:
            if (s->pos >= s->len && !tty_fill(p, s))
                return EOF;
            c = (unsigned char) s->s[s->pos++];
            goto fresh;
        default:
            return EOF;
        }
    }
    goto done;
fresh:
    if (c == '\n')
        s->lineno++;
    if (opt.verbose && s->type != SRC_ALIAS)
        outc(&out2, c);
done:
    if (p->record != NULL)
        str_addc(p->record, c);
    return c;
}

void pungetc(struct parser *p, int c)
{
    if (c == EOF)
        return;
    if (p->record != NULL && p->record->len > 0)
        p->record->len--;
    if (p->src->nunget < 4)
        p->src->unget[p->src->nunget++] = c;
}

/* True when the source has nothing left (sh -c: the last command may exec) */
int source_at_eof(struct parser *p)
{
    struct source *s = p->src;

    if (s->nunget > 0 || p->have_tok)
        return 0;
    if (s->type == SRC_STRING) {
        size_t i = s->pos;

        while (i < s->len && (s->s[i] == ' ' || s->s[i] == '\t' || s->s[i] == '\n'))
            i++;
        return i >= s->len;
    }
    return 0;
}
