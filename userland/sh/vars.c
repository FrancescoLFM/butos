/* Shell variables, local scopes, positional parameters, functions, aliases */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct var {
    char *name;
    char *value;        /* NULL: unset (may still carry attributes) */
    int flags;
    struct var *next;
};

#define NBUCKETS 64
static struct var *table[NBUCKETS];
static int nvars;

static unsigned hash(const char *s)
{
    unsigned h = 5381;

    while (*s)
        h = h * 33 + (unsigned char) *s++;
    return h % NBUCKETS;
}

static struct var *lookup(const char *name)
{
    for (struct var *v = table[hash(name)]; v != NULL; v = v->next)
        if (strcmp(v->name, name) == 0)
            return v;
    return NULL;
}

static struct var *create(const char *name)
{
    struct var *v = lookup(name);
    unsigned h;

    if (v != NULL)
        return v;
    v = xzalloc(sizeof(*v));
    v->name = xstrdup(name);
    h = hash(name);
    v->next = table[h];
    table[h] = v;
    nvars++;
    return v;
}

static void var_changed(const char *name)
{
    extern void getopts_reset(void);

    if (strcmp(name, "OPTIND") == 0)
        getopts_reset();
}

const char *getvar(const char *name)
{
    struct var *v = lookup(name);

    return v != NULL ? v->value : NULL;
}

int setvar(const char *name, const char *value, int flags)
{
    struct var *v = create(name);

    if (v->flags & V_READONLY)
        return -1;
    free(v->value);
    v->value = value != NULL ? xstrdup(value) : NULL;
    v->flags |= flags;
    if (opt.allexport)
        v->flags |= V_EXPORT;
    var_changed(name);
    return 0;
}

int setvar_int(const char *name, intmax_t n)
{
    char buf[32];

    snprintf(buf, sizeof(buf), "%jd", n);
    return setvar(name, buf, 0);
}

int unsetvar(const char *name)
{
    struct var *v = lookup(name);

    if (v == NULL)
        return 0;
    if (v->flags & V_READONLY)
        return -1;
    free(v->value);
    v->value = NULL;
    v->flags = 0;
    var_changed(name);
    return 0;
}

int var_flags(const char *name)
{
    struct var *v = lookup(name);

    return v != NULL ? v->flags : -1;
}

void var_setflags(const char *name, int flags)
{
    create(name)->flags |= flags;
}

/* name=value word of a command or of export/readonly/local */
int assign_word(const char *assign, int flags)
{
    const char *eq = strchr(assign, '=');
    char *name = xstrndup(assign, (size_t) (eq - assign));
    char *value = expand_assign(eq + 1);
    int r = setvar(name, value, flags);

    if (r < 0)
        sh_warn("%s: is read only", name);
    free(name);
    free(value);
    return r;
}

char **build_env(void)
{
    struct strv env;

    strv_init(&env);
    for (int i = 0; i < NBUCKETS; i++) {
        for (struct var *v = table[i]; v != NULL; v = v->next) {
            if ((v->flags & V_EXPORT) && v->value != NULL) {
                size_t n = strlen(v->name), m = strlen(v->value);
                char *s = xmalloc(n + m + 2);

                memcpy(s, v->name, n);
                s[n] = '=';
                memcpy(s + n + 1, v->value, m + 1);
                strv_add(&env, s);
            }
        }
    }
    return strv_finish(&env);
}

void vars_init(char **envp)
{
    for (char **e = envp; e != NULL && *e != NULL; e++) {
        const char *eq = strchr(*e, '=');
        char *name;

        if (eq == NULL)
            continue;
        name = xstrndup(*e, (size_t) (eq - *e));
        if (is_name(name))
            setvar(name, eq + 1, V_EXPORT);
        free(name);
    }
}

static int cmp_var(const void *a, const void *b)
{
    return strcmp((*(struct var *const *) a)->name, (*(struct var *const *) b)->name);
}

/* mode 0: set (all with values), 1: export -p, 2: readonly -p */
void vars_list(int mode)
{
    struct var **all = xmalloc(sizeof(struct var *) * (size_t) (nvars + 1));
    int n = 0;

    for (int i = 0; i < NBUCKETS; i++)
        for (struct var *v = table[i]; v != NULL; v = v->next)
            all[n++] = v;
    qsort(all, (size_t) n, sizeof(all[0]), cmp_var);
    for (int i = 0; i < n; i++) {
        struct var *v = all[i];

        if (mode == 0 && v->value == NULL)
            continue;
        if (mode == 1 && !(v->flags & V_EXPORT))
            continue;
        if (mode == 2 && !(v->flags & V_READONLY))
            continue;
        if (mode == 1)
            outs(&out1, "export ");
        else if (mode == 2)
            outs(&out1, "readonly ");
        outs(&out1, v->name);
        if (v->value != NULL) {
            outc(&out1, '=');
            outquoted(&out1, v->value);
        }
        outc(&out1, '\n');
    }
    free(all);
}

/* ------------------------------------------------------------------ scopes */

struct saved {
    char *name;
    char *value;
    int flags;
    int existed;
    struct saved *next;
};

struct scope {
    struct saved *list;
    struct scope *up;
};

static struct scope *scopes;
static int nscopes;

void scope_push(void)
{
    struct scope *s = xzalloc(sizeof(*s));

    s->up = scopes;
    scopes = s;
    nscopes++;
}

void scope_pop(void)
{
    struct scope *s = scopes;
    struct saved *e, *next;

    if (s == NULL)
        return;
    for (e = s->list; e != NULL; e = next) {
        struct var *v = create(e->name);

        next = e->next;
        free(v->value);
        v->value = e->existed ? e->value : NULL;
        v->flags = e->existed ? e->flags : 0;
        if (!e->existed)
            free(e->value);
        var_changed(e->name);
        free(e->name);
        free(e);
    }
    scopes = s->up;
    nscopes--;
    free(s);
}

void scope_local(const char *name)
{
    struct var *v;
    struct saved *e;

    if (scopes == NULL)
        return;
    for (e = scopes->list; e != NULL; e = e->next)
        if (strcmp(e->name, name) == 0)
            return;
    v = lookup(name);
    e = xzalloc(sizeof(*e));
    e->name = xstrdup(name);
    if (v != NULL) {
        e->existed = 1;
        e->value = v->value != NULL ? xstrdup(v->value) : NULL;
        e->flags = v->flags;
    }
    e->next = scopes->list;
    scopes->list = e;
}

int scope_depth(void)
{
    return nscopes;
}

void scope_unwind(int depth)
{
    while (nscopes > depth)
        scope_pop();
}

/* ------------------------------------------------------------------ positional parameters */

struct params posparams;
char *arg0;

void params_set(char **argv, int argc)
{
    struct params np;

    np.argc = argc;
    np.argv = xmalloc(sizeof(char *) * (size_t) (argc + 1));
    for (int i = 0; i < argc; i++)
        np.argv[i] = xstrdup(argv[i]);
    np.argv[argc] = NULL;
    params_free(&posparams);
    posparams = np;
}

void params_free(struct params *p)
{
    if (p->argv != NULL) {
        for (int i = 0; i < p->argc; i++)
            free(p->argv[i]);
        free(p->argv);
    }
    p->argv = NULL;
    p->argc = 0;
}

/* ------------------------------------------------------------------ functions */

static struct func *funcs;

struct func *func_lookup(const char *name)
{
    for (struct func *f = funcs; f != NULL; f = f->next)
        if (strcmp(f->name, name) == 0)
            return f;
    return NULL;
}

void func_release(struct func *f)
{
    if (--f->refs > 0)
        return;
    arena_free(f->arena);
    free(f->name);
    free(f);
}

int func_unset(const char *name)
{
    for (struct func **pp = &funcs; *pp != NULL; pp = &(*pp)->next) {
        if (strcmp((*pp)->name, name) == 0) {
            struct func *f = *pp;

            *pp = f->next;
            func_release(f);
            return 1;
        }
    }
    return 0;
}

void func_define(const char *name, struct node *body)
{
    struct func *f = xzalloc(sizeof(*f));

    func_unset(name);
    f->name = xstrdup(name);
    f->arena = arena_new();
    f->body = node_copy(f->arena, body);
    f->refs = 1;
    f->next = funcs;
    funcs = f;
}

void funcs_list(void)
{
    for (struct func *f = funcs; f != NULL; f = f->next) {
        struct str s;

        str_init(&s);
        str_fmt(&s, "%s() ", f->name);
        node_text(f->body, &s);
        outs(&out1, str_cstr(&s));
        outc(&out1, '\n');
        str_free(&s);
    }
}

/* ------------------------------------------------------------------ aliases */

static struct alias *aliases;

struct alias *alias_lookup(const char *name)
{
    for (struct alias *a = aliases; a != NULL; a = a->next)
        if (strcmp(a->name, name) == 0)
            return a;
    return NULL;
}

void alias_set(const char *name, const char *value)
{
    struct alias *a = alias_lookup(name);

    if (a != NULL) {
        /* An alias being expanded keeps its old text alive: leak it */
        if (!a->busy)
            free(a->value);
        a->value = xstrdup(value);
        return;
    }
    a = xzalloc(sizeof(*a));
    a->name = xstrdup(name);
    a->value = xstrdup(value);
    a->next = aliases;
    aliases = a;
}

int alias_unset(const char *name)
{
    for (struct alias **pp = &aliases; *pp != NULL; pp = &(*pp)->next) {
        if (strcmp((*pp)->name, name) == 0) {
            struct alias *a = *pp;

            *pp = a->next;
            if (!a->busy) {
                free(a->name);
                free(a->value);
                free(a);
            }
            return 0;
        }
    }
    return -1;
}

void alias_unset_all(void)
{
    while (aliases != NULL)
        alias_unset(aliases->name);
}

void alias_print(struct alias *a)
{
    outfmt(&out1, "alias %s=", a->name);
    outquoted(&out1, a->value);
    outc(&out1, '\n');
}

void alias_list(void)
{
    for (struct alias *a = aliases; a != NULL; a = a->next)
        alias_print(a);
}
