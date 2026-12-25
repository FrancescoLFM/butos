/*
 * Lexer and recursive descent parser (POSIX shell grammar).
 *
 * Words keep their source text (quotes, $..., `...` included): the expander
 * rescans them. Command substitutions are parsed here too (to find where
 * they end, `case` patterns included) and their text is recorded into the
 * enclosing word.
 */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

enum {
    T_EOF, T_NL, T_SEMI, T_AMP, T_PIPE, T_AND, T_OR, T_DSEMI, T_SEMIAND,
    T_LP, T_RP, T_REDIR, T_WORD,
};

static const char *const tokname[] = {
    "end of file", "newline", ";", "&", "|", "&&", "||", ";;", ";&", "(", ")", "redirection", "word",
};

int is_name_start(int c)
{
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int is_name_char(int c)
{
    return is_name_start(c) || (c >= '0' && c <= '9');
}

int is_name(const char *s)
{
    if (!is_name_start((unsigned char) *s))
        return 0;
    while (*++s)
        if (!is_name_char((unsigned char) *s))
            return 0;
    return 1;
}

static const char *const keywords[] = {
    "if", "then", "else", "elif", "fi", "do", "done", "case", "esac", "while", "until",
    "for", "in", "{", "}", "!", NULL,
};

int is_keyword(const char *s)
{
    for (int i = 0; keywords[i] != NULL; i++)
        if (strcmp(keywords[i], s) == 0)
            return 1;
    return 0;
}

static void syntax_error(struct parser *p, const char *fmt, ...) __attribute__((noreturn, format(printf, 2, 3)));

static void syntax_error(struct parser *p, const char *fmt, ...)
{
    char msg[256];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    cur_lineno = p->src->lineno;
    if (!p->nested || p->err != NULL)
        sh_warn("syntax error: %s", msg);
    longjmp(*p->err, 1);
}

static void unexpected(struct parser *p) __attribute__((noreturn));

static void unexpected(struct parser *p)
{
    if (p->tok == T_WORD)
        syntax_error(p, "unexpected '%s'", p->tokval);
    syntax_error(p, "unexpected %s", tokname[p->tok]);
}

/* ------------------------------------------------------------------ lexer */

static void lex_dollar(struct parser *p, struct str *w);
static void lex_dquote(struct parser *p, struct str *w);
static struct node *parse_clist(struct parser *p, int allow_empty);
static int peek(struct parser *p);

static int must_getc(struct parser *p, const char *what)
{
    int c = pgetc(p);

    if (c == EOF)
        syntax_error(p, "unterminated %s", what);
    return c;
}

static void lex_squote(struct parser *p, struct str *w)
{
    int c;

    while ((c = must_getc(p, "quoted string")) != '\'')
        str_addc(w, c);
    str_addc(w, '\'');
}

static void lex_bquote(struct parser *p, struct str *w)
{
    int c;

    while ((c = must_getc(p, "`...`")) != '`') {
        str_addc(w, c);
        if (c == '\\')
            str_addc(w, must_getc(p, "`...`"));
    }
    str_addc(w, '`');
}

/* Inside "...": the opening quote is already in w */
static void lex_dquote(struct parser *p, struct str *w)
{
    int c;

    for (;;) {
        c = must_getc(p, "quoted string");
        if (c == '"') {
            str_addc(w, c);
            return;
        }
        if (c == '\\') {
            int d = must_getc(p, "quoted string");

            if (d == '\n')
                continue;   /* line continuation */
            str_addc(w, c);
            str_addc(w, d);
            continue;
        }
        str_addc(w, c);
        if (c == '`') {
            lex_bquote(p, w);
        } else if (c == '$') {
            int d = pgetc(p);

            pungetc(p, d);
            if (d != '\'')     /* no $'...' inside double quotes */
                lex_dollar(p, w);
        }
    }
}

/* ${...}: "${" already in w */
static void lex_brace(struct parser *p, struct str *w)
{
    int c;

    for (;;) {
        c = must_getc(p, "${...}");
        if (c == '\\') {
            int d = must_getc(p, "${...}");

            if (d == '\n')
                continue;
            str_addc(w, c);
            str_addc(w, d);
            continue;
        }
        str_addc(w, c);
        switch (c) {
        case '}':
            return;
        case '\'':
            lex_squote(p, w);
            break;
        case '"':
            lex_dquote(p, w);
            break;
        case '`':
            lex_bquote(p, w);
            break;
        case '$':
            lex_dollar(p, w);
            break;
        }
    }
}

/* $((...)): "$((" already in w */
static void lex_arith(struct parser *p, struct str *w)
{
    int depth = 0, c;

    for (;;) {
        c = must_getc(p, "$((...))");
        if (c == ')') {
            if (depth == 0) {
                int d = must_getc(p, "$((...))");

                if (d != ')')
                    syntax_error(p, "missing '))'");
                str_addn(w, "))", 2);
                return;
            }
            depth--;
        } else if (c == '(') {
            depth++;
        }
        if (c == '\\') {
            str_addc(w, c);
            c = must_getc(p, "$((...))");
        }
        str_addc(w, c);
        if (c == '\'')
            lex_squote(p, w);
        else if (c == '"')
            lex_dquote(p, w);
        else if (c == '`')
            lex_bquote(p, w);
        else if (c == '$')
            lex_dollar(p, w);
    }
}

/* After a '$' (already in w) */
static void lex_dollar(struct parser *p, struct str *w)
{
    int c = pgetc(p);

    if (c == '{') {
        str_addc(w, c);
        lex_brace(p, w);
    } else if (c == '\'') {
        /* $'...' (ANSI-C quoting): backslash escapes the quote */
        str_addc(w, c);
        while ((c = must_getc(p, "$'...'")) != '\'') {
            str_addc(w, c);
            if (c == '\\')
                str_addc(w, must_getc(p, "$'...'"));
        }
        str_addc(w, c);
    } else if (c == '(') {
        int d = pgetc(p);

        if (d == '(') {
            str_addn(w, "((", 2);
            lex_arith(p, w);
            return;
        }
        pungetc(p, d);
        str_addc(w, '(');
        /* Command substitution: parse it, recording the characters read */
        {
            struct str rec;
            int own = p->record == NULL;
            int had = p->have_tok;

            if (had)
                syntax_error(p, "internal: token pending in $(");
            str_init(&rec);
            if (own)
                p->record = &rec;
            p->nested++;
            parse_clist(p, 1);
            if (peek(p) != T_RP)
                unexpected(p);
            p->have_tok = 0;
            p->nested--;
            if (own) {
                p->record = NULL;
                str_addn(w, rec.s, rec.len);
            }
            str_free(&rec);
        }
    } else {
        pungetc(p, c);
    }
}

/* Reads the pending here-document bodies (after the newline that ended their line) */
static void read_heredocs(struct parser *p)
{
    struct redir *r;

    for (r = p->heredocs; r != NULL; r = r->next) {
        struct str body, line;
        int c = 0;

        str_init(&body);
        str_init(&line);
        p->prompt = 2;
        for (;;) {
            line.len = 0;
            while ((c = pgetc(p)) != EOF && c != '\n') {
                if (r->strip && line.len == 0 && c == '\t')
                    continue;
                str_addc(&line, c);
            }
            str_cstr(&line);
            if (strcmp(line.s, r->word) == 0)
                break;
            if (c == EOF) {
                if (line.len > 0)
                    str_addn(&body, line.s, line.len), str_addc(&body, '\n');
                break;
            }
            str_addn(&body, line.s, line.len);
            str_addc(&body, '\n');
        }
        r->body = astrndup(p->arena, body.s ? body.s : "", body.len);
        str_free(&body);
        str_free(&line);
        if (c == EOF)
            break;
    }
    /* The list nodes live in the parse arena: just unlink them */
    p->heredocs = NULL;
    p->heredocs_tail = &p->heredocs;
}

static int lex_redir_op(struct parser *p, int c, int fd)
{
    int d = pgetc(p);

    if (c == '<') {
        p->tokfd = fd >= 0 ? fd : 0;
        if (d == '<') {
            int e = pgetc(p);

            if (e == '-') {
                p->tokrtype = R_HEREDOC;
                p->tokquoted = 1;   /* strip tabs */
            } else {
                pungetc(p, e);
                p->tokrtype = R_HEREDOC;
                p->tokquoted = 0;
            }
        } else if (d == '&') {
            p->tokrtype = R_DUPIN;
        } else if (d == '>') {
            p->tokrtype = R_RDWR;
        } else {
            pungetc(p, d);
            p->tokrtype = R_IN;
        }
    } else {
        p->tokfd = fd >= 0 ? fd : 1;
        if (d == '>')
            p->tokrtype = R_APPEND;
        else if (d == '&')
            p->tokrtype = R_DUPOUT;
        else if (d == '|')
            p->tokrtype = R_CLOBBER;
        else {
            pungetc(p, d);
            p->tokrtype = R_OUT;
        }
    }
    return T_REDIR;
}

static int lex(struct parser *p)
{
    struct str w;
    int c, quoted = 0;

    for (;;) {
        c = pgetc(p);
        if (c == ' ' || c == '\t')
            continue;
        if (c == '\\') {
            int d = pgetc(p);

            if (d == '\n')
                continue;
            pungetc(p, d);
            break;
        }
        if (c == '#') {
            while ((c = pgetc(p)) != EOF && c != '\n')
                ;
        }
        break;
    }
    p->toklineno = p->src->lineno;
    switch (c) {
    case EOF:
        return T_EOF;
    case '\n':
        if (p->heredocs != NULL)
            read_heredocs(p);
        return T_NL;
    case '&':
        if ((c = pgetc(p)) == '&')
            return T_AND;
        pungetc(p, c);
        return T_AMP;
    case '|':
        if ((c = pgetc(p)) == '|')
            return T_OR;
        pungetc(p, c);
        return T_PIPE;
    case ';':
        c = pgetc(p);
        if (c == ';')
            return T_DSEMI;
        if (c == '&')
            return T_SEMIAND;
        pungetc(p, c);
        return T_SEMI;
    case '(':
        return T_LP;
    case ')':
        return T_RP;
    case '<':
    case '>':
        return lex_redir_op(p, c, -1);
    }

    /* A word */
    str_init(&w);
    for (;;) {
        if (strchr(" \t\n;&|()<>", c) != NULL || c == EOF) {
            if ((c == '<' || c == '>') && !quoted && w.len > 0 && w.len < 4) {
                size_t i;

                for (i = 0; i < w.len && isdigit((unsigned char) w.s[i]); i++)
                    ;
                if (i == w.len) {
                    int fd = atoi(str_cstr(&w));

                    str_free(&w);
                    return lex_redir_op(p, c, fd);
                }
            }
            pungetc(p, c);
            break;
        }
        if (c == '\\') {
            int d = pgetc(p);

            if (d == '\n') {
                c = pgetc(p);
                continue;
            }
            str_addc(&w, c);
            if (d == EOF)
                break;
            str_addc(&w, d);
            quoted = 1;
        } else {
            str_addc(&w, c);
            if (c == '\'') {
                lex_squote(p, &w);
                quoted = 1;
            } else if (c == '"') {
                lex_dquote(p, &w);
                quoted = 1;
            } else if (c == '`') {
                lex_bquote(p, &w);
            } else if (c == '$') {
                lex_dollar(p, &w);
            }
        }
        c = pgetc(p);
    }
    p->tokval = astrndup(p->arena, w.s ? w.s : "", w.len);
    p->tokquoted = quoted;
    str_free(&w);
    return T_WORD;
}

/* ------------------------------------------------------------------ parser */

static int peek(struct parser *p)
{
    if (!p->have_tok) {
        p->tok = lex(p);
        p->have_tok = 1;
    }
    return p->tok;
}

static void consume(struct parser *p)
{
    p->have_tok = 0;
}

static int iskw(struct parser *p, const char *kw)
{
    return peek(p) == T_WORD && !p->tokquoted && strcmp(p->tokval, kw) == 0;
}

static void expect_kw(struct parser *p, const char *kw)
{
    if (!iskw(p, kw)) {
        if (p->tok == T_WORD)
            syntax_error(p, "unexpected '%s' (expecting '%s')", p->tokval, kw);
        syntax_error(p, "unexpected %s (expecting '%s')", tokname[p->tok], kw);
    }
    consume(p);
}

static void expect(struct parser *p, int tok)
{
    if (peek(p) != tok) {
        if (p->tok == T_WORD)
            syntax_error(p, "unexpected '%s' (expecting '%s')", p->tokval, tokname[tok]);
        syntax_error(p, "unexpected %s (expecting '%s')", tokname[p->tok], tokname[tok]);
    }
    consume(p);
}

static void skip_newlines(struct parser *p)
{
    while (peek(p) == T_NL)
        consume(p);
}

static struct node *mknode(struct parser *p, int type)
{
    struct node *n = aalloc(p->arena, sizeof(*n));

    n->type = type;
    n->lineno = p->toklineno;
    return n;
}

static struct node *mkbin(struct parser *p, int type, struct node *l, struct node *r)
{
    struct node *n = mknode(p, type);

    n->bin.left = l;
    n->bin.right = r;
    return n;
}

static struct node *seq(struct parser *p, struct node *list, struct node *n)
{
    return list == NULL ? n : mkbin(p, N_SEQ, list, n);
}

/* Expands an alias if the current token is a command name with one */
static int try_alias(struct parser *p)
{
    struct alias *a;
    struct source *s;

    if (peek(p) != T_WORD || p->tokquoted)
        return 0;
    a = alias_lookup(p->tokval);
    if (a == NULL || a->busy)
        return 0;
    consume(p);
    s = xzalloc(sizeof(*s));
    s->type = SRC_ALIAS;
    s->s = a->value;
    s->len = strlen(a->value);
    s->alias = a;
    s->lineno = p->src->lineno;
    s->prev = p->src;
    a->busy = 1;
    p->src = s;
    p->alias_blank = s->len > 0 && (a->value[s->len - 1] == ' ' || a->value[s->len - 1] == '\t');
    return 1;
}

static int at_list_end(struct parser *p)
{
    static const char *const ends[] = { "then", "else", "elif", "fi", "do", "done", "esac", "}", NULL };
    int t = peek(p);

    if (t == T_EOF || t == T_RP || t == T_DSEMI || t == T_SEMIAND)
        return 1;
    if (t == T_WORD && !p->tokquoted)
        for (int i = 0; ends[i] != NULL; i++)
            if (strcmp(ends[i], p->tokval) == 0)
                return 1;
    return 0;
}

static struct node *parse_andor(struct parser *p);
static struct node *parse_cmd(struct parser *p);

static struct node *parse_clist(struct parser *p, int allow_empty)
{
    struct node *list = NULL;

    skip_newlines(p);
    while (!at_list_end(p)) {
        struct node *n = parse_andor(p);
        int t = peek(p);

        if (t == T_AMP) {
            consume(p);
            n = mkbin(p, N_BG, n, NULL);
        } else if (t == T_SEMI) {
            consume(p);
        } else if (t != T_NL) {
            list = seq(p, list, n);
            break;
        }
        list = seq(p, list, n);
        skip_newlines(p);
    }
    if (list == NULL && !allow_empty) {
        peek(p);
        unexpected(p);
    }
    return list;
}

static struct node *parse_pipeline(struct parser *p)
{
    struct node *cmds[64];
    struct node *n;
    int neg = 0, count = 1;

    while (iskw(p, "!")) {
        consume(p);
        neg ^= 1;
    }
    cmds[0] = parse_cmd(p);
    while (peek(p) == T_PIPE) {
        consume(p);
        skip_newlines(p);
        if (count == 64)
            syntax_error(p, "pipeline too long");
        cmds[count++] = parse_cmd(p);
    }
    if (count == 1) {
        n = cmds[0];
    } else {
        n = mknode(p, N_PIPE);
        n->pipe.n = count;
        n->pipe.cmds = aalloc(p->arena, sizeof(struct node *) * (size_t) count);
        memcpy(n->pipe.cmds, cmds, sizeof(struct node *) * (size_t) count);
    }
    if (neg)
        n = mkbin(p, N_NOT, n, NULL);
    return n;
}

static struct node *parse_andor(struct parser *p)
{
    struct node *n = parse_pipeline(p);

    for (;;) {
        int t = peek(p);

        if (t != T_AND && t != T_OR)
            return n;
        consume(p);
        skip_newlines(p);
        n = mkbin(p, t == T_AND ? N_AND : N_OR, n, parse_pipeline(p));
    }
}

static struct redir *parse_redir(struct parser *p)
{
    struct redir *r = aalloc(p->arena, sizeof(*r));

    r->type = p->tokrtype;
    r->fd = p->tokfd;
    r->strip = r->type == R_HEREDOC && p->tokquoted;
    consume(p);
    if (peek(p) != T_WORD)
        unexpected(p);
    r->word = p->tokval;
    consume(p);
    if (r->type == R_HEREDOC) {
        int q;
        char *d = unquote(r->word, &q);

        r->word = astrdup(p->arena, d);
        free(d);
        r->expand = !q;
        *p->heredocs_tail = r;
        p->heredocs_tail = &r->next;
        /* r->next doubles as the pending list link until the body is read;
           the redirection list of the command is built separately */
    }
    return r;
}

/* Redirection list of a command: copies so that the pending heredoc chain
   (linked through ->next) and the command list don't interfere */
struct rlist {
    struct redir *head, **tail;
};

static void rlist_add(struct parser *p, struct rlist *l, struct redir *r)
{
    if (r->type == R_HEREDOC) {
        /* Keep the pending one (it receives the body), link a proxy */
        struct redir *proxy = aalloc(p->arena, sizeof(*proxy));

        *proxy = *r;
        proxy->next = NULL;
        proxy->body = (char *) r;  /* resolved by fix_heredocs */
        proxy->fd = r->fd;
        proxy->type = -R_HEREDOC - 1;
        r = proxy;
    }
    *l->tail = r;
    l->tail = &r->next;
}

static void parse_redirs(struct parser *p, struct rlist *l)
{
    while (peek(p) == T_REDIR)
        rlist_add(p, l, parse_redir(p));
}

static int is_assignment(const char *w)
{
    const char *eq = strchr(w, '=');

    if (eq == NULL || eq == w || !is_name_start((unsigned char) *w))
        return 0;
    for (const char *s = w; s < eq; s++)
        if (!is_name_char((unsigned char) *s))
            return 0;
    return 1;
}

static struct node *parse_simple(struct parser *p)
{
    struct node *n = mknode(p, N_CMD);
    struct strv words, assigns;
    struct rlist rl = { NULL, &rl.head };
    int i;

    strv_init(&words);
    strv_init(&assigns);
    p->alias_blank = 0;
    for (;;) {
        int t = peek(p);

        if (t == T_REDIR) {
            rlist_add(p, &rl, parse_redir(p));
            continue;
        }
        if (t != T_WORD)
            break;
        if (words.n == 0 && is_assignment(p->tokval)) {
            strv_add(&assigns, p->tokval);
            consume(p);
            continue;
        }
        if (words.n == 0 || p->alias_blank) {
            int was_blank = p->alias_blank;

            if (try_alias(p))
                continue;
            if (was_blank)
                p->alias_blank = 0;
        }
        if (words.n == 0 && assigns.n == 0 && rl.head == NULL && !p->tokquoted) {
            char *name = p->tokval;

            consume(p);
            if (peek(p) == T_LP) {
                struct node *f = mknode(p, N_FUNC);

                consume(p);
                expect(p, T_RP);
                skip_newlines(p);
                f->func.name = name;
                f->func.body = parse_cmd(p);
                free(words.v);
                free(assigns.v);
                return f;
            }
            strv_add(&words, name);
            continue;
        }
        strv_add(&words, p->tokval);
        consume(p);
    }
    if (words.n == 0 && assigns.n == 0 && rl.head == NULL)
        unexpected(p);
    n->cmd.nwords = words.n;
    n->cmd.words = aalloc(p->arena, sizeof(char *) * (size_t) (words.n + 1));
    for (i = 0; i < words.n; i++)
        n->cmd.words[i] = words.v[i];
    n->cmd.nassigns = assigns.n;
    n->cmd.assigns = aalloc(p->arena, sizeof(char *) * (size_t) (assigns.n + 1));
    for (i = 0; i < assigns.n; i++)
        n->cmd.assigns[i] = assigns.v[i];
    free(words.v);
    free(assigns.v);
    n->redirs = rl.head;
    return n;
}

static struct node *parse_if_tail(struct parser *p)
{
    struct node *n = mknode(p, N_IF);

    n->nif.cond = parse_clist(p, 0);
    expect_kw(p, "then");
    n->nif.then = parse_clist(p, 0);
    if (iskw(p, "elif")) {
        consume(p);
        n->nif.els = parse_if_tail(p);
        return n;
    }
    if (iskw(p, "else")) {
        consume(p);
        n->nif.els = parse_clist(p, 0);
    }
    expect_kw(p, "fi");
    return n;
}

static struct node *parse_for(struct parser *p)
{
    struct node *n = mknode(p, N_FOR);
    struct strv words;

    if (peek(p) != T_WORD || !is_name(p->tokval))
        syntax_error(p, "bad for loop variable");
    n->nfor.var = p->tokval;
    consume(p);
    skip_newlines(p);
    strv_init(&words);
    if (iskw(p, "in")) {
        consume(p);
        n->nfor.has_in = 1;
        while (peek(p) == T_WORD) {
            strv_add(&words, p->tokval);
            consume(p);
        }
        if (peek(p) != T_SEMI && p->tok != T_NL)
            unexpected(p);
        consume(p);
    } else if (peek(p) == T_SEMI) {
        consume(p);
    }
    skip_newlines(p);
    n->nfor.nwords = words.n;
    n->nfor.words = aalloc(p->arena, sizeof(char *) * (size_t) (words.n + 1));
    for (int i = 0; i < words.n; i++)
        n->nfor.words[i] = words.v[i];
    free(words.v);
    expect_kw(p, "do");
    n->nfor.body = parse_clist(p, 0);
    expect_kw(p, "done");
    return n;
}

static struct node *parse_case(struct parser *p)
{
    struct node *n = mknode(p, N_CASE);
    struct caseitem **tail = &n->ncase.items;

    if (peek(p) != T_WORD)
        unexpected(p);
    n->ncase.word = p->tokval;
    consume(p);
    skip_newlines(p);
    expect_kw(p, "in");
    skip_newlines(p);
    while (!iskw(p, "esac")) {
        struct caseitem *it = aalloc(p->arena, sizeof(*it));
        struct strv pats;

        strv_init(&pats);
        if (peek(p) == T_LP)
            consume(p);
        for (;;) {
            if (peek(p) != T_WORD)
                unexpected(p);
            strv_add(&pats, p->tokval);
            consume(p);
            if (peek(p) != T_PIPE)
                break;
            consume(p);
        }
        expect(p, T_RP);
        it->npats = pats.n;
        it->pats = aalloc(p->arena, sizeof(char *) * (size_t) (pats.n + 1));
        for (int i = 0; i < pats.n; i++)
            it->pats[i] = pats.v[i];
        free(pats.v);
        it->body = parse_clist(p, 1);
        if (peek(p) == T_DSEMI) {
            consume(p);
        } else if (p->tok == T_SEMIAND) {
            consume(p);
            it->fallthrough = 1;
        } else if (!iskw(p, "esac")) {
            unexpected(p);
        }
        *tail = it;
        tail = &it->next;
        skip_newlines(p);
    }
    consume(p);
    return n;
}

static struct node *parse_cmd(struct parser *p)
{
    struct node *n;
    struct rlist rl = { NULL, &rl.head };
    int t;

    while (try_alias(p))
        ;
    t = peek(p);
    if (t == T_LP) {
        consume(p);
        n = mknode(p, N_SUBSHELL);
        n->bin.left = parse_clist(p, 0);
        expect(p, T_RP);
    } else if (t == T_WORD && !p->tokquoted && is_keyword(p->tokval)) {
        const char *kw = p->tokval;

        if (strcmp(kw, "if") == 0) {
            consume(p);
            n = parse_if_tail(p);
        } else if (strcmp(kw, "while") == 0 || strcmp(kw, "until") == 0) {
            consume(p);
            n = mknode(p, kw[0] == 'w' ? N_WHILE : N_UNTIL);
            n->loop.cond = parse_clist(p, 0);
            expect_kw(p, "do");
            n->loop.body = parse_clist(p, 0);
            expect_kw(p, "done");
        } else if (strcmp(kw, "for") == 0) {
            consume(p);
            n = parse_for(p);
        } else if (strcmp(kw, "case") == 0) {
            consume(p);
            n = parse_case(p);
        } else if (strcmp(kw, "{") == 0) {
            consume(p);
            n = mknode(p, N_GROUP);
            n->bin.left = parse_clist(p, 0);
            expect_kw(p, "}");
        } else {
            unexpected(p);
        }
    } else if (t == T_WORD && !p->tokquoted && strcmp(p->tokval, "function") == 0) {
        /* ksh/bash style: function name [()] compound-command */
        consume(p);
        if (peek(p) != T_WORD)
            unexpected(p);
        n = mknode(p, N_FUNC);
        n->func.name = p->tokval;
        consume(p);
        if (peek(p) == T_LP) {
            consume(p);
            expect(p, T_RP);
        }
        skip_newlines(p);
        n->func.body = parse_cmd(p);
        return n;
    } else if (t == T_WORD || t == T_REDIR) {
        return parse_simple(p);
    } else {
        unexpected(p);
    }
    parse_redirs(p, &rl);
    n->redirs = rl.head;
    return n;
}

/* Resolves here-doc proxies (bodies are known once the line is complete) */
static void fix_redirs(struct redir *r)
{
    for (; r != NULL; r = r->next) {
        if (r->type == -R_HEREDOC - 1) {
            struct redir *real = (struct redir *) r->body;

            r->type = R_HEREDOC;
            r->body = real->body != NULL ? real->body : "";
        }
    }
}

static void fix_heredocs(struct node *n)
{
    if (n == NULL)
        return;
    fix_redirs(n->redirs);
    switch (n->type) {
    case N_PIPE:
        for (int i = 0; i < n->pipe.n; i++)
            fix_heredocs(n->pipe.cmds[i]);
        break;
    case N_AND: case N_OR: case N_SEQ: case N_BG: case N_NOT: case N_SUBSHELL: case N_GROUP:
        fix_heredocs(n->bin.left);
        fix_heredocs(n->bin.right);
        break;
    case N_IF:
        fix_heredocs(n->nif.cond);
        fix_heredocs(n->nif.then);
        fix_heredocs(n->nif.els);
        break;
    case N_WHILE: case N_UNTIL:
        fix_heredocs(n->loop.cond);
        fix_heredocs(n->loop.body);
        break;
    case N_FOR:
        fix_heredocs(n->nfor.body);
        break;
    case N_CASE:
        for (struct caseitem *it = n->ncase.items; it != NULL; it = it->next)
            fix_heredocs(it->body);
        break;
    case N_FUNC:
        fix_heredocs(n->func.body);
        break;
    }
}

static void discard_line(struct parser *p)
{
    struct source *s;

    /* Drop alias sources and the rest of the current terminal line */
    while (p->src->type == SRC_ALIAS) {
        s = p->src;
        p->src = s->prev;
        source_free(s);
    }
    p->src->nunget = 0;
    if (p->src->type == SRC_TTY)
        p->src->pos = p->src->len;
    p->have_tok = 0;
    p->heredocs = NULL;
    p->heredocs_tail = &p->heredocs;
    p->record = NULL;
    p->nested = 0;
}

struct node *parse_command(struct parser *p)
{
    jmp_buf jb;
    jmp_buf *saved = p->err;
    struct node *volatile list = NULL;
    int r;

    p->prompt = 1;
    p->err = &jb;
    if ((r = setjmp(jb)) != 0) {
        p->err = saved;
        discard_line(p);
        if (r == 2) {
            laststatus = 130;
            return NULL;
        }
        return PARSE_ERROR;
    }
    if (peek(p) == T_EOF) {
        consume(p);
        p->err = saved;
        return PARSE_EOF;
    }
    if (p->tok == T_NL) {
        consume(p);
        p->err = saved;
        return NULL;
    }
    for (;;) {
        struct node *n = parse_andor(p);
        int t = peek(p), sep = 0;

        if (t == T_AMP) {
            consume(p);
            n = mkbin(p, N_BG, n, NULL);
            sep = 1;
        } else if (t == T_SEMI) {
            consume(p);
            sep = 1;
        }
        list = seq(p, list, n);
        t = peek(p);
        if (t == T_NL) {
            consume(p);
            break;
        }
        if (t == T_EOF)
            break;
        if (!sep)
            unexpected(p);
    }
    if (p->heredocs != NULL)
        syntax_error(p, "here-document without a body");
    p->err = saved;
    fix_heredocs(list);
    return list;
}

struct node *parse_cmdsubst(struct arena *a, const char *s, size_t len, size_t *used)
{
    struct parser p;
    struct source *src = source_string(s, len);
    jmp_buf jb;
    struct node *volatile n = NULL;

    parser_init(&p, src);
    arena_free(p.arena);
    p.arena = a;
    p.nested = 1;
    p.err = &jb;
    if (setjmp(jb) == 0) {
        n = parse_clist(&p, 1);
        if (peek(&p) != T_RP)
            unexpected(&p);
        *used = src->pos;
        fix_heredocs(n);
    } else {
        *used = len;
        n = NULL;
    }
    p.arena = NULL;
    parser_done(&p);
    source_free(src);
    return n;
}

/* ------------------------------------------------------------------ copy and text */

static char **copy_words(struct arena *a, char **w, int n)
{
    char **r = aalloc(a, sizeof(char *) * (size_t) (n + 1));

    for (int i = 0; i < n; i++)
        r[i] = astrdup(a, w[i]);
    return r;
}

static struct redir *copy_redirs(struct arena *a, struct redir *r)
{
    struct redir *head = NULL, **tail = &head;

    for (; r != NULL; r = r->next) {
        struct redir *c = aalloc(a, sizeof(*c));

        *c = *r;
        c->next = NULL;
        c->word = astrdup(a, r->word);
        if (r->body != NULL)
            c->body = astrdup(a, r->body);
        *tail = c;
        tail = &c->next;
    }
    return head;
}

struct node *node_copy(struct arena *a, struct node *n)
{
    struct node *c;

    if (n == NULL)
        return NULL;
    c = aalloc(a, sizeof(*c));
    *c = *n;
    c->redirs = copy_redirs(a, n->redirs);
    switch (n->type) {
    case N_CMD:
        c->cmd.words = copy_words(a, n->cmd.words, n->cmd.nwords);
        c->cmd.assigns = copy_words(a, n->cmd.assigns, n->cmd.nassigns);
        break;
    case N_PIPE:
        c->pipe.cmds = aalloc(a, sizeof(struct node *) * (size_t) n->pipe.n);
        for (int i = 0; i < n->pipe.n; i++)
            c->pipe.cmds[i] = node_copy(a, n->pipe.cmds[i]);
        break;
    case N_AND: case N_OR: case N_SEQ: case N_BG: case N_NOT: case N_SUBSHELL: case N_GROUP:
        c->bin.left = node_copy(a, n->bin.left);
        c->bin.right = node_copy(a, n->bin.right);
        break;
    case N_IF:
        c->nif.cond = node_copy(a, n->nif.cond);
        c->nif.then = node_copy(a, n->nif.then);
        c->nif.els = node_copy(a, n->nif.els);
        break;
    case N_WHILE: case N_UNTIL:
        c->loop.cond = node_copy(a, n->loop.cond);
        c->loop.body = node_copy(a, n->loop.body);
        break;
    case N_FOR:
        c->nfor.var = astrdup(a, n->nfor.var);
        c->nfor.words = copy_words(a, n->nfor.words, n->nfor.nwords);
        c->nfor.body = node_copy(a, n->nfor.body);
        break;
    case N_CASE: {
        struct caseitem **tail = &c->ncase.items;

        c->ncase.word = astrdup(a, n->ncase.word);
        for (struct caseitem *it = n->ncase.items; it != NULL; it = it->next) {
            struct caseitem *ci = aalloc(a, sizeof(*ci));

            *ci = *it;
            ci->next = NULL;
            ci->pats = copy_words(a, it->pats, it->npats);
            ci->body = node_copy(a, it->body);
            *tail = ci;
            tail = &ci->next;
        }
        break;
    }
    case N_FUNC:
        c->func.name = astrdup(a, n->func.name);
        c->func.body = node_copy(a, n->func.body);
        break;
    }
    return c;
}

static void text_redirs(struct redir *r, struct str *o)
{
    static const char *const ops[] = { "<", ">", ">|", ">>", "<>", "<&", ">&", "<<" };

    for (; r != NULL; r = r->next) {
        int type = r->type < 0 ? R_HEREDOC : r->type;
        int deffd = (type == R_IN || type == R_RDWR || type == R_DUPIN || type == R_HEREDOC) ? 0 : 1;

        str_addc(o, ' ');
        if (r->fd != deffd)
            str_fmt(o, "%d", r->fd);
        str_adds(o, ops[type]);
        if (type == R_HEREDOC && r->strip)
            str_addc(o, '-');
        str_adds(o, r->word);
    }
}

static void text_list(struct node *n, struct str *o)
{
    node_text(n, o);
    if (n != NULL && n->type != N_BG)
        str_addc(o, ';');
}

void node_text(struct node *n, struct str *o)
{
    if (n == NULL)
        return;
    switch (n->type) {
    case N_CMD:
        for (int i = 0; i < n->cmd.nassigns; i++) {
            if (i > 0)
                str_addc(o, ' ');
            str_adds(o, n->cmd.assigns[i]);
        }
        for (int i = 0; i < n->cmd.nwords; i++) {
            if (i > 0 || n->cmd.nassigns > 0)
                str_addc(o, ' ');
            str_adds(o, n->cmd.words[i]);
        }
        break;
    case N_PIPE:
        for (int i = 0; i < n->pipe.n; i++) {
            if (i > 0)
                str_adds(o, " | ");
            node_text(n->pipe.cmds[i], o);
        }
        break;
    case N_AND:
    case N_OR:
        node_text(n->bin.left, o);
        str_adds(o, n->type == N_AND ? " && " : " || ");
        node_text(n->bin.right, o);
        break;
    case N_SEQ:
        node_text(n->bin.left, o);
        str_adds(o, n->bin.left->type == N_BG ? " " : "; ");
        node_text(n->bin.right, o);
        break;
    case N_BG:
        node_text(n->bin.left, o);
        str_adds(o, " &");
        break;
    case N_NOT:
        str_adds(o, "! ");
        node_text(n->bin.left, o);
        break;
    case N_SUBSHELL:
        str_addc(o, '(');
        node_text(n->bin.left, o);
        str_addc(o, ')');
        break;
    case N_GROUP:
        str_adds(o, "{ ");
        text_list(n->bin.left, o);
        str_adds(o, " }");
        break;
    case N_IF:
        str_adds(o, "if ");
        text_list(n->nif.cond, o);
        str_adds(o, " then ");
        text_list(n->nif.then, o);
        if (n->nif.els != NULL) {
            str_adds(o, " else ");
            text_list(n->nif.els, o);
        }
        str_adds(o, " fi");
        break;
    case N_WHILE:
    case N_UNTIL:
        str_adds(o, n->type == N_WHILE ? "while " : "until ");
        text_list(n->loop.cond, o);
        str_adds(o, " do ");
        text_list(n->loop.body, o);
        str_adds(o, " done");
        break;
    case N_FOR:
        str_fmt(o, "for %s", n->nfor.var);
        if (n->nfor.has_in) {
            str_adds(o, " in");
            for (int i = 0; i < n->nfor.nwords; i++) {
                str_addc(o, ' ');
                str_adds(o, n->nfor.words[i]);
            }
        }
        str_adds(o, "; do ");
        text_list(n->nfor.body, o);
        str_adds(o, " done");
        break;
    case N_CASE:
        str_fmt(o, "case %s in", n->ncase.word);
        for (struct caseitem *it = n->ncase.items; it != NULL; it = it->next) {
            str_adds(o, " ");
            for (int i = 0; i < it->npats; i++) {
                if (i > 0)
                    str_addc(o, '|');
                str_adds(o, it->pats[i]);
            }
            str_adds(o, ") ");
            node_text(it->body, o);
            str_adds(o, it->fallthrough ? " ;&" : " ;;");
        }
        str_adds(o, " esac");
        break;
    case N_FUNC:
        str_fmt(o, "%s() ", n->func.name);
        node_text(n->func.body, o);
        break;
    }
    text_redirs(n->redirs, o);
}
