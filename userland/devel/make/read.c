/* make: makefile parser */
#include "make.h"

#include <errno.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct words include_dirs;
char *default_goal;

enum { OP_NONE, OP_ASSIGN, OP_RULE };
enum { P_FILE, P_PATTERN, P_SUFFIX, P_DEFAULT };

struct pending {
    int kind;
    struct file *f;
    char *name;                 /* pattern target / suffix from */
    char *to;
    struct words pre, oo;
};

struct cond {
    int parent_on, on, done, seen_else;
};

static struct cond *conds;
static int nconds, capconds;

struct reader {
    const char *text;
    size_t pos, len;
    struct loc loc;
    int next_line;
    /* rule context */
    int in_rule;
    struct recipe *recipe;
    struct pending *pend;
    int npend, cappend;
};

static int cond_on(void)
{
    return nconds == 0 || conds[nconds - 1].on;
}

/* ---- line reading ---- */

static int phys_line(struct reader *rd, struct buf *out)
{
    const char *s = rd->text + rd->pos, *end = rd->text + rd->len, *nl;
    size_t n;

    if (rd->pos >= rd->len)
        return 0;
    nl = memchr(s, '\n', (size_t) (end - s));
    n = nl ? (size_t) (nl - s) : (size_t) (end - s);
    rd->pos += n + (nl ? 1 : 0);
    if (n > 0 && s[n - 1] == '\r')
        n--;
    buf_addn(out, s, n);
    if (out->s == NULL)
        buf_adds(out, "");
    rd->next_line++;
    return 1;
}

static int ends_with_backslash(struct buf *b)
{
    size_t k = 0;

    while (k < b->len && b->s[b->len - 1 - k] == '\\')
        k++;
    return k % 2 == 1;
}

/* Reads a logical line. raw: no joining (define bodies). *recipe is set for
   tab-indented lines inside a rule (continuations kept for the shell). */
static int get_line(struct reader *rd, struct buf *out, int raw, int *recipe)
{
    buf_free(out);
    *recipe = 0;
    rd->loc.line = rd->next_line + 1;
    if (!phys_line(rd, out))
        return 0;
    if (raw)
        return 1;
    if (out->s[0] == '\t' && rd->in_rule) {
        *recipe = 1;
        while (ends_with_backslash(out)) {
            struct buf next;

            buf_init(&next);
            buf_addc(out, '\n');
            if (!phys_line(rd, &next))
                break;
            buf_adds(out, next.s[0] == '\t' ? next.s + 1 : next.s);
            buf_free(&next);
        }
        return 1;
    }
    while (ends_with_backslash(out)) {
        struct buf next;
        const char *p;

        out->s[--out->len] = '\0';
        while (out->len > 0 && is_ws((unsigned char) out->s[out->len - 1]))
            out->s[--out->len] = '\0';
        buf_init(&next);
        if (!phys_line(rd, &next))
            break;
        for (p = next.s; is_ws((unsigned char) *p); p++)
            ;
        if (out->len > 0 && *p)
            buf_addc(out, ' ');
        buf_adds(out, p);
        buf_free(&next);
    }
    return 1;
}

static void strip_comment(struct buf *b)
{
    for (size_t i = 0; i < b->len; i++) {
        if (b->s[i] == '\\' && b->s[i + 1] == '#') {
            memmove(b->s + i, b->s + i + 1, b->len - i);
            b->len--;
        } else if (b->s[i] == '#') {
            b->s[i] = '\0';
            b->len = i;
            return;
        }
    }
}

/* ---- syntax helpers ---- */

/* Finds the first top-level assignment operator or rule colon.
   *pos is the start of the operator, *op one of = : ? + ! */
static int find_op(const char *s, const char *end, const char **pos, int *op)
{
    for (const char *p = s; p < end && *p; p++) {
        if (*p == '$' && (p[1] == '(' || p[1] == '{')) {
            const char *q = find_close(p + 1);

            if (q == NULL || q >= end)
                return OP_NONE;
            p = q;
            continue;
        }
        if (*p == '=') {
            *op = '=';
            *pos = p;
            if (p > s) {
                char c = p[-1];

                if (c == ':') {
                    *op = ':';
                    *pos = (p - 1 > s && p[-2] == ':') ? (p - 2 > s && p[-3] == ':' ? p - 3 : p - 2) : p - 1;
                } else if (c == '+' || c == '?' || c == '!') {
                    *op = c;
                    *pos = p - 1;
                }
            }
            return OP_ASSIGN;
        }
        if (*p == ':') {
            if (p[1] == '=' || (p[1] == ':' && (p[2] == '=' || (p[2] == ':' && p[3] == '='))))
                continue;
            *pos = p;
            return OP_RULE;
        }
    }
    return OP_NONE;
}

static const char *find_top(const char *s, char c)
{
    for (const char *p = s; *p; p++) {
        if (*p == '$' && (p[1] == '(' || p[1] == '{')) {
            const char *q = find_close(p + 1);

            if (q == NULL)
                return NULL;
            p = q;
            continue;
        }
        if (*p == c)
            return p;
    }
    return NULL;
}

static const char *skip_ws(const char *p)
{
    while (is_ws((unsigned char) *p))
        p++;
    return p;
}

/* Is s the directive word w followed by whitespace or the end? */
static const char *directive(const char *s, const char *w)
{
    size_t n = strlen(w);

    if (strncmp(s, w, n) != 0 || (s[n] != '\0' && !is_ws((unsigned char) s[n])))
        return NULL;
    return skip_ws(s + n);
}

/* Directive word used as a prefix (override, export, include...), but not
   as a variable name ("export = x", "override += y") */
static const char *prefix(const char *s, const char *w)
{
    const char *r = directive(s, w);

    if (r == NULL || r[0] == '=')
        return NULL;
    if (strchr(":+?!", r[0]) != NULL && (r[1] == '=' || (r[0] == ':' && r[1] == ':')))
        return NULL;
    return r;
}

/* "include = x" and friends are assignments, not directives */
static int is_assignment(const char *s)
{
    const char *pos;
    int op;

    return find_op(s, s + strlen(s), &pos, &op) == OP_ASSIGN;
}

/* Splits expanded words, grouping archive members: lib.a(x.o y.o) */
static void split_names(struct words *out, const char *s)
{
    struct words raw = {0};

    words_split(&raw, s);
    for (int i = 0; i < raw.n; i++) {
        char *open = strchr(raw.w[i], '(');

        if (open != NULL && strchr(open, ')') == NULL) {
            struct buf members;
            size_t alen = (size_t) (open - raw.w[i]);
            const char *m;
            size_t n;
            const char *t;

            buf_init(&members);
            buf_adds(&members, open + 1);
            while (++i < raw.n) {
                char *close = strchr(raw.w[i], ')');

                buf_addc(&members, ' ');
                if (close) {
                    buf_addn(&members, raw.w[i], (size_t) (close - raw.w[i]));
                    break;
                }
                buf_adds(&members, raw.w[i]);
            }
            t = members.s;
            while ((m = next_word(&t, &n)) != NULL) {
                struct buf one;

                buf_init(&one);
                buf_addn(&one, open - alen, alen);
                buf_addc(&one, '(');
                buf_addn(&one, m, n);
                buf_addc(&one, ')');
                words_add(out, one.s);
                buf_free(&one);
            }
            buf_free(&members);
            continue;
        }
        if (strpbrk(raw.w[i], "*?[") != NULL && strchr(raw.w[i], '%') == NULL &&
            strchr(raw.w[i], '(') == NULL) {
            glob_t g;

            memset(&g, 0, sizeof(g));
            if (glob(raw.w[i], 0, NULL, &g) == 0 && g.gl_pathc > 0) {
                for (size_t k = 0; k < g.gl_pathc; k++)
                    words_add(out, g.gl_pathv[k]);
                globfree(&g);
                continue;
            }
            globfree(&g);
        }
        words_add(out, raw.w[i]);
    }
    words_free(&raw);
}

/* ---- rule context ---- */

static struct pending *pend_add(struct reader *rd, int kind)
{
    struct pending *p;

    if (rd->npend == rd->cappend) {
        rd->cappend = rd->cappend ? rd->cappend * 2 : 8;
        rd->pend = xrealloc(rd->pend, sizeof(*rd->pend) * (size_t) rd->cappend);
    }
    p = &rd->pend[rd->npend++];
    memset(p, 0, sizeof(*p));
    p->kind = kind;
    return p;
}

static void rule_end(struct reader *rd)
{
    struct recipe *r = rd->recipe;

    for (int i = 0; i < rd->npend; i++) {
        struct pending *p = &rd->pend[i];

        switch (p->kind) {
        case P_FILE:
            if (r->n > 0) {
                if (p->f->recipe != NULL && p->f->recipe->n > 0 && p->f->recipe != r) {
                    warning(&r->loc, "overriding recipe for target '%s'", p->f->name);
                    warning(&p->f->loc, "ignoring old recipe for target '%s'", p->f->name);
                }
                p->f->recipe = r;
                p->f->loc = r->loc;
            }
            break;
        case P_PATTERN:
            prule_add(p->name, &p->pre, &p->oo, r);
            break;
        case P_SUFFIX:
            if (r->n > 0)
                suffix_rule_set(p->name, p->to, r);
            break;
        case P_DEFAULT:
            default_recipe = r;
            break;
        }
        free(p->name);
        free(p->to);
        words_free(&p->pre);
        words_free(&p->oo);
    }
    rd->npend = 0;
    rd->in_rule = 0;
    rd->recipe = NULL;
}

static int is_special(const char *t)
{
    static const char *const specials[] = {
        ".PHONY", ".PRECIOUS", ".SECONDARY", ".INTERMEDIATE", ".SILENT", ".IGNORE", ".SUFFIXES",
        ".DEFAULT", ".POSIX", ".ONESHELL", ".DELETE_ON_ERROR", ".EXPORT_ALL_VARIABLES",
        ".NOTPARALLEL", ".LOW_RESOLUTION_TIME", ".SECONDEXPANSION", ".NOEXPORT", ".WAIT",
        ".NOTINTERMEDIATE", ".KEEP_STATE", NULL,
    };

    for (int i = 0; specials[i]; i++)
        if (strcmp(t, specials[i]) == 0)
            return 1;
    return 0;
}

static void special_target(struct reader *rd, const char *t, struct words *pre)
{
    if (strcmp(t, ".PHONY") == 0) {
        for (int i = 0; i < pre->n; i++)
            file_get(pre->w[i])->phony = 1;
    } else if (strcmp(t, ".PRECIOUS") == 0 || strcmp(t, ".SECONDARY") == 0) {
        for (int i = 0; i < pre->n; i++)
            file_get(pre->w[i])->precious = 1;
    } else if (strcmp(t, ".SILENT") == 0) {
        if (pre->n == 0)
            silent_all = 1;
        for (int i = 0; i < pre->n; i++)
            file_get(pre->w[i])->silent = 1;
    } else if (strcmp(t, ".IGNORE") == 0) {
        if (pre->n == 0)
            ignore_all = 1;
        for (int i = 0; i < pre->n; i++)
            file_get(pre->w[i])->ignore = 1;
    } else if (strcmp(t, ".SUFFIXES") == 0) {
        if (pre->n == 0)
            words_free(&suffixes);
        for (int i = 0; i < pre->n; i++)
            if (!is_suffix(pre->w[i]))
                words_add(&suffixes, pre->w[i]);
    } else if (strcmp(t, ".DEFAULT") == 0) {
        pend_add(rd, P_DEFAULT);
    } else if (strcmp(t, ".POSIX") == 0) {
        posix_mode = 1;
    } else if (strcmp(t, ".ONESHELL") == 0) {
        oneshell = 1;
    } else if (strcmp(t, ".DELETE_ON_ERROR") == 0) {
        delete_on_error = 1;
    } else if (strcmp(t, ".EXPORT_ALL_VARIABLES") == 0) {
        export_all = 1;
    }
}

static int goal_candidate(const char *t)
{
    if (strchr(t, '%') != NULL)
        return 0;
    return t[0] != '.' || strchr(t, '/') != NULL;
}

static void add_target(struct reader *rd, const char *t, struct words *pre, struct words *oo,
                       int dbl, const char *stem)
{
    char *from, *to;
    struct file *f;

    if (is_special(t)) {
        special_target(rd, t, pre);
        return;
    }
    if (strchr(t, '%') != NULL) {
        struct pending *p = pend_add(rd, P_PATTERN);

        p->name = xstrdup(t);
        for (int i = 0; i < pre->n; i++)
            words_add(&p->pre, pre->w[i]);
        for (int i = 0; i < oo->n; i++)
            words_add(&p->oo, oo->w[i]);
        return;
    }
    if (pre->n == 0 && oo->n == 0 && split_suffix_rule(t, &from, &to)) {
        struct pending *p = pend_add(rd, P_SUFFIX);

        p->name = from;
        p->to = to;
        return;
    }
    f = file_get(t);
    if (default_goal == NULL && goal_candidate(t))
        default_goal = xstrdup(t);
    if (dbl) {
        struct dcrule *dc = xmalloc(sizeof(*dc)), **pp;

        if (f->is_target && !f->double_colon)
            fatal(&rd->loc, "target file '%s' has both : and :: entries", t);
        f->double_colon = 1;
        dc->deps = NULL;
        dc->recipe = rd->recipe;
        dc->next = NULL;
        for (int i = 0; i < pre->n; i++) {
            struct dep **dp = &dc->deps;

            while (*dp)
                dp = &(*dp)->next;
            *dp = xmalloc(sizeof(**dp));
            (*dp)->file = file_get(pre->w[i]);
            (*dp)->file->mentioned = 1;
            (*dp)->next = NULL;
        }
        for (pp = &f->dc; *pp; pp = &(*pp)->next)
            ;
        *pp = dc;
        f->is_target = 1;
        return;
    }
    if (f->double_colon)
        fatal(&rd->loc, "target file '%s' has both : and :: entries", t);
    f->is_target = 1;
    for (int i = 0; i < pre->n; i++)
        file_add_dep(f, file_get(pre->w[i]), 0);
    for (int i = 0; i < oo->n; i++)
        file_add_dep(f, file_get(oo->w[i]), 1);
    if (stem != NULL) {
        free(f->stem);
        f->stem = xstrdup(stem);
    }
    pend_add(rd, P_FILE)->f = f;
}

/* Splits expanded prerequisites at '|' (order-only) */
static void split_prereqs(const char *s, struct words *pre, struct words *oo)
{
    const char *bar = strchr(s, '|');

    if (bar == NULL) {
        split_names(pre, s);
    } else {
        char *left = xstrndup(s, (size_t) (bar - s));

        split_names(pre, left);
        split_names(oo, bar + 1);
        free(left);
    }
}

static void parse_tvar(struct tvar **list, const char *s)
{
    struct tvar *tv = xmalloc(sizeof(*tv)), **pp;
    const char *pos;
    int op;
    char *name;

    memset(tv, 0, sizeof(*tv));
    for (;;) {
        const char *r;

        s = skip_ws(s);
        if ((r = prefix(s, "override")) != NULL) {
            tv->override = 1;
            s = r;
        } else if ((r = prefix(s, "export")) != NULL) {
            tv->export = 1;
            s = r;
        } else if ((r = prefix(s, "private")) != NULL) {
            s = r;
        } else {
            break;
        }
    }
    find_op(s, s + strlen(s), &pos, &op);
    name = expandn(s, (size_t) (pos - s));
    tv->name = trim(name);
    free(name);
    tv->op = op;
    pos += op == '=' ? 1 : (pos[0] == ':' && pos[1] == ':' ? (pos[2] == ':' ? 4 : 3) : 2);
    tv->value = xstrdup(skip_ws(pos));
    for (pp = list; *pp; pp = &(*pp)->next)
        ;
    *pp = tv;
}

static void rule_line(struct reader *rd, const char *s, const char *colon)
{
    const char *rest = colon + 1, *semi, *pos;
    int dbl = 0, op;
    char *targets_s, *body, *inline_recipe = NULL;
    struct words targets = {0}, pre = {0}, oo = {0};

    if (*rest == ':') {
        dbl = 1;
        rest++;
    }
    semi = find_top(rest, ';');
    body = semi ? xstrndup(rest, (size_t) (semi - rest)) : xstrdup(rest);
    if (semi)
        inline_recipe = xstrdup(skip_ws(semi + 1));
    targets_s = expandn(s, (size_t) (colon - s));
    split_names(&targets, targets_s);
    free(targets_s);

    rd->recipe = recipe_new(&rd->loc);
    rd->in_rule = 1;

    switch (find_op(body, body + strlen(body), &pos, &op)) {
    case OP_ASSIGN:
        /* Target- or pattern-specific variable */
        for (int i = 0; i < targets.n; i++) {
            if (strchr(targets.w[i], '%') != NULL) {
                struct patvar *pv = xmalloc(sizeof(*pv)), **pp;

                pv->pattern = xstrdup(targets.w[i]);
                pv->tvars = NULL;
                pv->next = NULL;
                parse_tvar(&pv->tvars, body);
                for (pp = &patvars; *pp; pp = &(*pp)->next)
                    ;
                *pp = pv;
            } else {
                parse_tvar(&file_get(targets.w[i])->tvars, body);
            }
        }
        rd->in_rule = 0;
        break;
    case OP_RULE: {
        /* Static pattern rule: targets: target-pattern: prereq-patterns */
        char *tpat = expandn(body, (size_t) (pos - body)), *tp = trim(tpat);
        char *pp = expand(pos + 1);
        struct words ppre = {0}, poo = {0};

        split_prereqs(pp, &ppre, &poo);
        for (int i = 0; i < targets.n; i++) {
            const char *stem;
            size_t stemlen;
            struct words tpre = {0}, too = {0};
            char *st;

            if (!pattern_match(tp, targets.w[i], strlen(targets.w[i]), &stem, &stemlen)) {
                warning(&rd->loc, "target '%s' doesn't match the target pattern", targets.w[i]);
                continue;
            }
            st = xstrndup(stem, stemlen);
            for (int k = 0; k < ppre.n + poo.n; k++) {
                const char *w = k < ppre.n ? ppre.w[k] : poo.w[k - ppre.n];
                const char *pct = strchr(w, '%');
                struct buf b;

                buf_init(&b);
                if (pct) {
                    buf_addn(&b, w, (size_t) (pct - w));
                    buf_adds(&b, st);
                    buf_adds(&b, pct + 1);
                } else {
                    buf_adds(&b, w);
                }
                words_add(k < ppre.n ? &tpre : &too, b.s);
                buf_free(&b);
            }
            add_target(rd, targets.w[i], &tpre, &too, dbl, st);
            words_free(&tpre);
            words_free(&too);
            free(st);
        }
        words_free(&ppre);
        words_free(&poo);
        free(tpat);
        free(tp);
        free(pp);
        break;
    }
    default: {
        char *p = expand(body);

        split_prereqs(p, &pre, &oo);
        free(p);
        for (int i = 0; i < targets.n; i++)
            add_target(rd, targets.w[i], &pre, &oo, dbl, NULL);
        break;
    }
    }
    if (inline_recipe != NULL && rd->in_rule)
        recipe_add(rd->recipe, inline_recipe, rd->loc.line);
    free(inline_recipe);
    free(body);
    words_free(&targets);
    words_free(&pre);
    words_free(&oo);
}

/* ---- conditionals ---- */

static int parse_cond_args(const char *s, char **a, char **b)
{
    s = skip_ws(s);
    if (*s == '(') {
        const char *close = find_close(s), *comma;
        char *inner;
        int depth = 0;

        if (close == NULL)
            return -1;
        inner = xstrndup(s + 1, (size_t) (close - s - 1));
        for (comma = inner; *comma; comma++) {
            if (*comma == '(' || *comma == '{')
                depth++;
            else if (*comma == ')' || *comma == '}')
                depth--;
            else if (*comma == ',' && depth == 0)
                break;
        }
        if (*comma != ',') {
            free(inner);
            return -1;
        }
        {
            char *x = xstrndup(inner, (size_t) (comma - inner));

            *a = trim(x);
            *b = trim(comma + 1);
            free(x);
        }
        free(inner);
        return 0;
    }
    if (*s == '"' || *s == '\'') {
        char q = *s;
        const char *e = strchr(s + 1, q);

        if (e == NULL)
            return -1;
        *a = xstrndup(s + 1, (size_t) (e - s - 1));
        s = skip_ws(e + 1);
        if (*s != '"' && *s != '\'') {
            free(*a);
            return -1;
        }
        q = *s;
        e = strchr(s + 1, q);
        if (e == NULL) {
            free(*a);
            return -1;
        }
        *b = xstrndup(s + 1, (size_t) (e - s - 1));
        return 0;
    }
    return -1;
}

/* Evaluates "ifeq ...", "ifdef ..." (kw is the keyword) */
static int eval_cond(struct reader *rd, const char *kw, const char *args)
{
    if (strcmp(kw, "ifdef") == 0 || strcmp(kw, "ifndef") == 0) {
        char *e = expand(args), *name = trim(e);
        struct var *v = var_lookup(name);
        int def = v != NULL && v->value[0] != '\0';

        free(e);
        free(name);
        return kw[2] == 'd' ? def : !def;
    } else {
        char *a, *b, *ea, *eb;
        int eq;

        if (parse_cond_args(args, &a, &b) < 0)
            fatal(&rd->loc, "invalid syntax in conditional");
        ea = expand(a);
        eb = expand(b);
        eq = strcmp(ea, eb) == 0;
        free(a);
        free(b);
        free(ea);
        free(eb);
        return kw[2] == 'e' ? eq : !eq;
    }
}

static const char *cond_keyword(const char *s, const char **args)
{
    static const char *const kws[] = {"ifeq", "ifneq", "ifdef", "ifndef", NULL};

    for (int i = 0; kws[i]; i++) {
        size_t n = strlen(kws[i]);

        if (strncmp(s, kws[i], n) == 0 && (s[n] == '\0' || is_ws((unsigned char) s[n]) || s[n] == '(')) {
            *args = s + n;
            return kws[i];
        }
    }
    return NULL;
}

/* Returns 1 if the line was a conditional directive */
static int conditional(struct reader *rd, const char *s, int file_base)
{
    const char *args, *kw = cond_keyword(s, &args), *r;

    if (kw != NULL) {
        struct cond c;

        if (nconds == capconds) {
            capconds = capconds ? capconds * 2 : 8;
            conds = xrealloc(conds, sizeof(*conds) * (size_t) capconds);
        }
        c.parent_on = cond_on();
        c.on = c.parent_on ? eval_cond(rd, kw, args) : 0;
        c.done = c.on || !c.parent_on;
        c.seen_else = 0;
        conds[nconds++] = c;
        return 1;
    }
    if ((r = directive(s, "else")) != NULL) {
        struct cond *c;

        if (nconds <= file_base)
            fatal(&rd->loc, "extraneous 'else'");
        c = &conds[nconds - 1];
        if (c->seen_else)
            fatal(&rd->loc, "only one 'else' per conditional");
        if (*r == '\0') {
            c->seen_else = 1;
            c->on = c->parent_on && !c->done;
            c->done = 1;
        } else if ((kw = cond_keyword(r, &args)) != NULL) {
            if (c->done)
                c->on = 0;
            else {
                c->on = eval_cond(rd, kw, args);
                c->done = c->on;
            }
        } else {
            fatal(&rd->loc, "extraneous text after 'else' directive");
        }
        return 1;
    }
    if ((r = directive(s, "endif")) != NULL) {
        if (nconds <= file_base)
            fatal(&rd->loc, "extraneous 'endif'");
        nconds--;
        return 1;
    }
    return 0;
}

/* ---- assignments, define, include, export ---- */

static void assignment(struct reader *rd, const char *s, int override, int exp)
{
    const char *pos;
    int op;
    char *raw, *name;
    const char *val;
    struct var *v;

    find_op(s, s + strlen(s), &pos, &op);
    raw = expandn(s, (size_t) (pos - s));
    name = trim(raw);
    free(raw);
    if (*name == '\0')
        fatal(&rd->loc, "empty variable name");
    val = pos + (op == '=' ? 1 : (pos[0] == ':' && pos[1] == ':' ? (pos[2] == ':' ? 4 : 3) : 2));
    val = skip_ws(val);
    v = var_assign(name, op, val, override ? O_OVERRIDE : O_FILE);
    if (exp && v != NULL)
        v->exported = 1;
    free(name);
}

static void define_var(struct reader *rd, const char *s, int override, int exp)
{
    struct buf body, line;
    char *head = trim(s), *name;
    int op = '=', depth = 1, rec;
    size_t n = strlen(head);
    int first = 1;

    /* Optional operator after the name */
    if (n >= 3 && strcmp(head + n - 3, "::=") == 0) {
        op = ':';
        head[n - 3] = '\0';
    } else if (n >= 2 && head[n - 1] == '=' && strchr(":+?!", head[n - 2]) != NULL) {
        op = head[n - 2];
        head[n - 2] = '\0';
    } else if (n >= 1 && head[n - 1] == '=') {
        head[n - 1] = '\0';
    }
    if (cond_on()) {
        char *e = expand(head);

        name = trim(e);
        free(e);
    } else {
        name = xstrdup("");
    }
    buf_init(&body);
    buf_adds(&body, "");
    buf_init(&line);
    for (;;) {
        const char *t;

        if (!get_line(rd, &line, 1, &rec))
            fatal(&rd->loc, "missing 'endef', unterminated 'define'");
        t = skip_ws(line.s);
        if (directive(t, "endef") != NULL || (strncmp(t, "endef", 5) == 0 && t[5] == '#')) {
            if (--depth == 0)
                break;
        } else if (directive(t, "define") != NULL) {
            depth++;
        }
        if (!first)
            buf_addc(&body, '\n');
        first = 0;
        buf_adds(&body, line.s);
    }
    buf_free(&line);
    if (cond_on()) {
        struct var *v;

        if (op == '+' || op == ':' || op == '!' || op == '?')
            v = var_assign(name, op, body.s, override ? O_OVERRIDE : O_FILE);
        else
            v = var_set(name, body.s, override ? O_OVERRIDE : O_FILE, F_RECURSIVE);
        if (exp && v)
            v->exported = 1;
    }
    buf_free(&body);
    free(head);
    free(name);
}

static int read_file_text(const char *name, char **text, size_t *len)
{
    FILE *f = strcmp(name, "-") == 0 ? stdin : fopen(name, "r");
    struct buf b;
    char tmp[4096];
    size_t n;

    if (f == NULL)
        return -1;
    buf_init(&b);
    buf_adds(&b, "");
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0)
        buf_addn(&b, tmp, n);
    if (f != stdin)
        fclose(f);
    *len = b.len;
    *text = buf_take(&b);
    return 0;
}

static void parse(struct reader *rd);

static void parse_text(const char *text, size_t len, const char *fname, int first_line)
{
    struct reader rd;
    struct loc *saved = cur_loc;

    memset(&rd, 0, sizeof(rd));
    rd.text = text;
    rd.len = len;
    rd.loc.file = intern(fname);
    rd.next_line = first_line;
    parse(&rd);
    free(rd.pend);
    cur_loc = saved;
}

static void add_makefile_list(const char *name)
{
    struct var *v = var_global("MAKEFILE_LIST");
    struct buf b;

    buf_init(&b);
    if (v != NULL)
        buf_adds(&b, v->value);
    buf_addc(&b, ' ');
    buf_adds(&b, name);
    var_set("MAKEFILE_LIST", b.s, O_FILE, F_SIMPLE);
    buf_free(&b);
}

int read_makefile(const char *name, int must_exist)
{
    char *text;
    size_t len;
    char *path = xstrdup(name);

    if (read_file_text(path, &text, &len) < 0 && name[0] != '/') {
        for (int i = 0; i < include_dirs.n; i++) {
            free(path);
            path = xmalloc(strlen(include_dirs.w[i]) + strlen(name) + 2);
            sprintf(path, "%s/%s", include_dirs.w[i], name);
            if (read_file_text(path, &text, &len) == 0)
                goto found;
        }
        free(path);
        path = NULL;
    } else {
        goto found;
    }
    if (must_exist) {
        error(cur_loc, "%s: %s", name, strerror(ENOENT));
        return -1;
    }
    free(path);
    return -1;
found:
    add_makefile_list(path);
    parse_text(text, len, path, 0);
    free(text);
    free(path);
    return 0;
}

void read_buffer(const char *text, const char *fname)
{
    int line = cur_loc ? cur_loc->line - 1 : 0;

    parse_text(text, strlen(text), fname, line);
}

static void include_line(struct reader *rd, const char *args, int must)
{
    char *e = expand(args);
    struct words ws = {0};

    words_split(&ws, e);
    for (int i = 0; i < ws.n; i++) {
        if (strpbrk(ws.w[i], "*?[") != NULL) {
            glob_t g;

            memset(&g, 0, sizeof(g));
            if (glob(ws.w[i], 0, NULL, &g) == 0)
                for (size_t k = 0; k < g.gl_pathc; k++)
                    read_makefile(g.gl_pathv[k], must);
            globfree(&g);
            continue;
        }
        if (read_makefile(ws.w[i], 0) < 0 && must)
            fatal(&rd->loc, "%s: No such file or directory", ws.w[i]);
    }
    words_free(&ws);
    free(e);
}

static void export_line(struct reader *rd, const char *rest, int how)
{
    char *e;
    struct words ws = {0};

    if (*rest == '\0') {
        export_all = how > 0;
        return;
    }
    if (how > 0 && is_assignment(rest)) {
        assignment(rd, rest, 0, 1);
        return;
    }
    e = expand(rest);
    words_split(&ws, e);
    for (int i = 0; i < ws.n; i++)
        var_export(ws.w[i], how);
    words_free(&ws);
    free(e);
}

static void parse(struct reader *rd)
{
    struct buf line;
    int file_base = nconds;
    int rec;

    buf_init(&line);
    while (get_line(rd, &line, 0, &rec)) {
        const char *s, *r, *pos;
        int override = 0, op;

        cur_loc = &rd->loc;
        if (rec) {
            if (cond_on())
                recipe_add(rd->recipe, line.s + 1, rd->loc.line);
            continue;
        }
        strip_comment(&line);
        s = skip_ws(line.s);
        if (*s == '\0')
            continue;
        if (conditional(rd, s, file_base))
            continue;
        if (!cond_on()) {
            /* Skipped define bodies must still be consumed */
            if ((r = prefix(s, "override")) != NULL || (r = prefix(s, "export")) != NULL)
                s = r;
            if ((r = prefix(s, "define")) != NULL)
                define_var(rd, r, 0, 0);
            continue;
        }
        if ((r = prefix(s, "include")) != NULL || (r = prefix(s, "-include")) != NULL ||
            (r = prefix(s, "sinclude")) != NULL) {
            if (rd->in_rule)
                rule_end(rd);
            include_line(rd, r, s[0] == 'i');
            continue;
        }
        if ((r = prefix(s, "override")) != NULL) {
            override = 1;
            s = r;
        }
        if ((r = prefix(s, "define")) != NULL) {
            if (rd->in_rule)
                rule_end(rd);
            define_var(rd, r, override, 0);
            continue;
        }
        if ((r = prefix(s, "export")) != NULL) {
            const char *d;

            if (rd->in_rule)
                rule_end(rd);
            if ((d = prefix(r, "define")) != NULL)
                define_var(rd, d, override, 1);
            else if (override && is_assignment(r))
                assignment(rd, r, 1, 1);
            else
                export_line(rd, r, 1);
            continue;
        }
        if ((r = prefix(s, "unexport")) != NULL) {
            if (rd->in_rule)
                rule_end(rd);
            export_line(rd, r, -1);
            continue;
        }
        if (directive(s, "endef") != NULL)
            fatal(&rd->loc, "extraneous 'endef'");
        if (prefix(s, "vpath") != NULL)
            continue;
        switch (find_op(s, s + strlen(s), &pos, &op)) {
        case OP_ASSIGN:
            if (rd->in_rule)
                rule_end(rd);
            assignment(rd, s, override, 0);
            continue;
        case OP_RULE:
            if (rd->in_rule)
                rule_end(rd);
            rule_line(rd, s, pos);
            continue;
        default: {
            char *e = expand(s);
            const char *t = skip_ws(e);

            if (*t != '\0') {
                const char *c;
                int op2;

                if (find_op(t, t + strlen(t), &c, &op2) == OP_RULE) {
                    if (rd->in_rule)
                        rule_end(rd);
                    rule_line(rd, t, c);
                } else {
                    fatal(&rd->loc, "missing separator");
                }
            }
            free(e);
            continue;
        }
        }
    }
    if (rd->in_rule)
        rule_end(rd);
    if (nconds > file_base)
        fatal(&rd->loc, "missing 'endif'");
    buf_free(&line);
}
