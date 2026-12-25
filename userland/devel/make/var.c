/* make: macros (variables), scopes, precedence and the recipe environment */
#include "make.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VAR_BUCKETS 256

static struct var *globals[VAR_BUCKETS];
static char *env_shell;         /* SHELL of the environment, passed through */
struct scope *cur_scope;
int env_overrides;
int export_all;

static unsigned hash(const char *s)
{
    unsigned h = 5381;

    while (*s)
        h = h * 33 + (unsigned char) *s++;
    return h % VAR_BUCKETS;
}

static int is_number(const char *s)
{
    if (*s == '\0')
        return 0;
    for (; *s; s++)
        if (!isdigit((unsigned char) *s))
            return 0;
    return 1;
}

struct var *var_global(const char *name)
{
    for (struct var *v = globals[hash(name)]; v != NULL; v = v->next)
        if (strcmp(v->name, name) == 0)
            return v;
    return NULL;
}

struct var *var_lookup(const char *name)
{
    int numeric = -1;

    for (struct scope *sc = cur_scope; sc != NULL; sc = sc->parent) {
        for (struct var *v = sc->vars; v != NULL; v = v->next)
            if (strcmp(v->name, name) == 0)
                return v;
        if (sc->call_frame) {
            if (numeric < 0)
                numeric = is_number(name);
            if (numeric)
                return NULL;
        }
    }
    return var_global(name);
}

/* export/unexport directives naming variables not defined yet */
static struct words pending_export, pending_unexport;

static int pending_has(struct words *ws, const char *name)
{
    for (int i = 0; i < ws->n; i++)
        if (strcmp(ws->w[i], name) == 0)
            return 1;
    return 0;
}

void var_export(const char *name, int how)
{
    struct var *v = var_global(name);

    if (v != NULL)
        v->exported = how;
    else
        words_add(how > 0 ? &pending_export : &pending_unexport, name);
}

static struct var *var_new(const char *name, const char *value, enum origin o, enum flavor f)
{
    struct var *v = xmalloc(sizeof(*v));

    v->name = xstrdup(name);
    v->value = xstrdup(value);
    v->origin = o;
    v->flavor = f;
    v->exported = 0;
    v->expanding = 0;
    v->next = NULL;
    return v;
}

struct var *var_set(const char *name, const char *value, enum origin o, enum flavor f)
{
    struct var *v = var_global(name);

    if (v != NULL) {
        if (o < v->origin)
            return v;
        if (v->expanding) {
            /* Assigning while expanding the old value (from $(eval)): keep it alive */
            v->value = xstrdup(value);
        } else {
            free(v->value);
            v->value = xstrdup(value);
        }
        v->origin = o;
        v->flavor = f;
        return v;
    }
    v = var_new(name, value, o, f);
    if (pending_has(&pending_export, name))
        v->exported = 1;
    else if (pending_has(&pending_unexport, name))
        v->exported = -1;
    v->next = globals[hash(name)];
    globals[hash(name)] = v;
    return v;
}

char *var_value(const char *name)
{
    struct var *v = var_lookup(name);
    char *s;

    if (v == NULL)
        return xstrdup("");
    if (v->flavor == F_SIMPLE)
        return xstrdup(v->value);
    if (v->expanding)
        fatal(cur_loc, "Recursive variable '%s' references itself (eventually)", name);
    v->expanding = 1;
    s = expand(v->value);
    v->expanding = 0;
    return s;
}

static char *shell_value(const char *cmd)
{
    int status;
    char *exp = expand(cmd);
    char *out = run_shell_capture(exp, &status);
    char st[16];

    free(exp);
    snprintf(st, sizeof(st), "%d", status);
    var_set(".SHELLSTATUS", st, O_AUTOMATIC, F_SIMPLE);
    return out;
}

struct var *var_assign(const char *name, int op, const char *value, enum origin o)
{
    struct var *v = var_global(name);
    char *val;

    if (v != NULL && o < v->origin)
        return v;
    switch (op) {
    case '?':
        if (v != NULL)
            return v;
        return var_set(name, value, o, F_RECURSIVE);
    case ':':
        val = expand(value);
        v = var_set(name, val, o, F_SIMPLE);
        free(val);
        return v;
    case '!':
        val = shell_value(value);
        v = var_set(name, val, o, F_SIMPLE);
        free(val);
        return v;
    case '+':
        if (v == NULL)
            return var_set(name, value, o, F_RECURSIVE);
        {
            struct buf b;
            enum flavor f = v->flavor;

            buf_init(&b);
            buf_adds(&b, v->value);
            if (f == F_SIMPLE)
                val = expand(value);
            else
                val = xstrdup(value);
            if (b.len > 0 && *val)
                buf_addc(&b, ' ');
            buf_adds(&b, val);
            free(val);
            v = var_set(name, b.s ? b.s : "", o, f);
            buf_free(&b);
            return v;
        }
    default:
        return var_set(name, value, o, F_RECURSIVE);
    }
}

struct var *scope_set(struct scope *sc, const char *name, const char *value, enum flavor f)
{
    struct var *v;

    for (v = sc->vars; v != NULL; v = v->next)
        if (strcmp(v->name, name) == 0) {
            free(v->value);
            v->value = xstrdup(value);
            v->flavor = f;
            return v;
        }
    v = var_new(name, value, O_FILE, f);
    v->next = sc->vars;
    sc->vars = v;
    return v;
}

void scope_push(struct scope *sc)
{
    sc->parent = cur_scope;
    cur_scope = sc;
}

void scope_pop(struct scope *sc)
{
    cur_scope = sc->parent;
}

void scope_free(struct scope *sc)
{
    struct var *v = sc->vars, *next;

    for (; v != NULL; v = next) {
        next = v->next;
        free(v->name);
        free(v->value);
        free(v);
    }
    sc->vars = NULL;
}

const char *origin_name(enum origin o)
{
    switch (o) {
    case O_DEFAULT:         return "default";
    case O_ENV:             return "environment";
    case O_FILE:            return "file";
    case O_ENV_OVERRIDE:    return "environment override";
    case O_CMDLINE:         return "command line";
    case O_OVERRIDE:        return "override";
    case O_AUTOMATIC:       return "automatic";
    }
    return "undefined";
}

void var_import_env(char **envp)
{
    for (; envp != NULL && *envp != NULL; envp++) {
        const char *eq = strchr(*envp, '=');
        char *name;
        struct var *v;

        if (eq == NULL || eq == *envp)
            continue;
        name = xstrndup(*envp, (size_t) (eq - *envp));
        if (strcmp(name, "SHELL") == 0) {
            env_shell = xstrdup(*envp);
        } else if (strcmp(name, "MAKEFLAGS") != 0 && strcmp(name, "MFLAGS") != 0 &&
                   strcmp(name, "MAKELEVEL") != 0) {
            v = var_set(name, eq + 1, env_overrides ? O_ENV_OVERRIDE : O_ENV, F_RECURSIVE);
            v->exported = 1;
        }
        free(name);
    }
}

static int valid_name(const char *s)
{
    if (!(isalpha((unsigned char) *s) || *s == '_'))
        return 0;
    for (s++; *s; s++)
        if (!(isalnum((unsigned char) *s) || *s == '_'))
            return 0;
    return 1;
}

char **var_make_env(void)
{
    char **env = NULL;
    int n = 0, cap = 0;
    int have_shell = 0;

    for (int i = 0; i < VAR_BUCKETS; i++)
        for (struct var *v = globals[i]; v != NULL; v = v->next) {
            int exp = v->exported == 1 ||
                      (v->exported == 0 && (v->origin == O_CMDLINE || (export_all && valid_name(v->name))));
            struct buf b;
            char *val;

            if (!exp || v->origin == O_AUTOMATIC || strcmp(v->name, "MAKELEVEL") == 0)
                continue;
            if (strcmp(v->name, "SHELL") == 0)
                have_shell = 1;
            val = var_value(v->name);
            buf_init(&b);
            buf_adds(&b, v->name);
            buf_addc(&b, '=');
            buf_adds(&b, val);
            free(val);
            if (n + 3 >= cap) {
                cap = cap ? cap * 2 : 64;
                env = xrealloc(env, sizeof(char *) * (size_t) cap);
            }
            env[n++] = buf_take(&b);
        }
    if (n + 3 >= cap) {
        cap += 4;
        env = xrealloc(env, sizeof(char *) * (size_t) cap);
    }
    if (!have_shell && env_shell != NULL)
        env[n++] = xstrdup(env_shell);
    {
        char lvl[32];

        snprintf(lvl, sizeof(lvl), "MAKELEVEL=%d", makelevel + 1);
        env[n++] = xstrdup(lvl);
    }
    env[n] = NULL;
    return env;
}

void var_print_all(void)
{
    printf("# Variables\n");
    for (int i = 0; i < VAR_BUCKETS; i++)
        for (struct var *v = globals[i]; v != NULL; v = v->next)
            printf("# %s\n%s %s %s\n", origin_name(v->origin), v->name,
                   v->flavor == F_SIMPLE ? ":=" : "=", v->value);
    printf("\n");
}
