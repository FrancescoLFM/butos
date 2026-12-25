/* make: macro expansion, automatic variables and the GNU make functions */
#include "make.h"

#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

struct autovars *cur_auto;

static const char *find_close_n(const char *s, const char *end)
{
    char open = *s, close = open == '(' ? ')' : '}';
    int depth = 0;

    for (; s < end && *s; s++) {
        if (*s == open)
            depth++;
        else if (*s == close && --depth == 0)
            return s;
    }
    return NULL;
}

const char *find_close(const char *s)
{
    return find_close_n(s, s + strlen(s));
}

char *expandn(const char *s, size_t n)
{
    struct buf b;

    buf_init(&b);
    expand_into(&b, s, n);
    return buf_take(&b);
}

char *expand(const char *s)
{
    return expandn(s, strlen(s));
}

/* ---- automatic variables ---- */

static void add_dir_or_file(struct buf *out, const char *val, int want_dir)
{
    const char *w;
    size_t n;
    struct buf b;

    buf_init(&b);
    while ((w = next_word(&val, &n)) != NULL) {
        const char *slash = NULL;

        for (size_t i = 0; i < n; i++)
            if (w[i] == '/')
                slash = w + i;
        if (want_dir) {
            if (slash == NULL)
                buf_addword(&b, ".", 1);
            else if (slash == w)
                buf_addword(&b, "/", 1);
            else
                buf_addword(&b, w, (size_t) (slash - w));
        } else {
            if (slash == NULL)
                buf_addword(&b, w, n);
            else
                buf_addword(&b, slash + 1, n - (size_t) (slash + 1 - w));
        }
    }
    if (b.s != NULL)
        buf_adds(out, b.s);
    buf_free(&b);
}

/* Returns 1 if name is an automatic variable (and appends its value) */
static int auto_var(struct buf *out, const char *name)
{
    const char *val;

    if (cur_auto == NULL || name[0] == '\0' || (name[1] != '\0' && (name[2] != '\0' ||
        (name[1] != 'D' && name[1] != 'F'))))
        return 0;
    switch (name[0]) {
    case '@': val = cur_auto->at; break;
    case '<': val = cur_auto->lt; break;
    case '*': val = cur_auto->star; break;
    case '%': val = cur_auto->pct; break;
    case '^': val = cur_auto->hat; break;
    case '+': val = cur_auto->plus; break;
    case '?': val = cur_auto->qmark; break;
    case '|': val = cur_auto->bar; break;
    default:
        return 0;
    }
    if (val == NULL)
        val = "";
    if (name[1] == '\0')
        buf_adds(out, val);
    else
        add_dir_or_file(out, val, name[1] == 'D');
    return 1;
}

static void var_into(struct buf *out, const char *name)
{
    struct var *v;

    if (auto_var(out, name))
        return;
    v = var_lookup(name);
    if (v == NULL)
        return;
    if (v->flavor == F_SIMPLE) {
        buf_adds(out, v->value);
        return;
    }
    if (v->expanding)
        fatal(cur_loc, "Recursive variable '%s' references itself (eventually)", name);
    v->expanding = 1;
    expand_into(out, v->value, strlen(v->value));
    v->expanding = 0;
}

/* ---- patterns ---- */

int pattern_match(const char *pat, const char *w, size_t wlen, const char **stem, size_t *stemlen)
{
    const char *pct = strchr(pat, '%');
    size_t plen, slen;

    if (pct == NULL) {
        if (strlen(pat) == wlen && strncmp(pat, w, wlen) == 0) {
            if (stem) {
                *stem = w;
                *stemlen = 0;
            }
            return 1;
        }
        return 0;
    }
    plen = (size_t) (pct - pat);
    slen = strlen(pct + 1);
    if (wlen < plen + slen || strncmp(w, pat, plen) != 0 ||
        strncmp(w + wlen - slen, pct + 1, slen) != 0)
        return 0;
    if (stem) {
        *stem = w + plen;
        *stemlen = wlen - plen - slen;
    }
    return 1;
}

char *patsubst_word(const char *pat, const char *rep, const char *w, size_t wlen, int *matched)
{
    const char *stem;
    size_t stemlen;
    const char *pct;
    struct buf b;

    if (!pattern_match(pat, w, wlen, &stem, &stemlen)) {
        *matched = 0;
        return xstrndup(w, wlen);
    }
    *matched = 1;
    pct = strchr(rep, '%');
    if (pct == NULL || strchr(pat, '%') == NULL)
        return xstrdup(rep);
    buf_init(&b);
    buf_addn(&b, rep, (size_t) (pct - rep));
    buf_addn(&b, stem, stemlen);
    buf_adds(&b, pct + 1);
    return buf_take(&b);
}

static void patsubst_into(struct buf *out, const char *pat, const char *rep, const char *text)
{
    const char *w;
    size_t n;
    struct buf b;

    buf_init(&b);
    while ((w = next_word(&text, &n)) != NULL) {
        int m;
        char *r = patsubst_word(pat, rep, w, n, &m);

        buf_addword(&b, r, strlen(r));
        free(r);
    }
    if (b.s)
        buf_adds(out, b.s);
    buf_free(&b);
}

/* ---- $(shell) ---- */

char *run_shell_capture(const char *cmd, int *status)
{
    int fds[2];
    pid_t pid;
    struct buf b;
    char tmp[512];
    ssize_t n;
    int st = 0;
    char *shell = var_value("SHELL");

    *status = 127;
    if (*shell == '\0') {
        free(shell);
        shell = xstrdup("/bin/sh");
    }
    fflush(stdout);
    if (pipe(fds) < 0) {
        free(shell);
        return xstrdup("");
    }
    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        free(shell);
        return xstrdup("");
    }
    if (pid == 0) {
        close(fds[0]);
        if (fds[1] != 1) {
            dup2(fds[1], 1);
            close(fds[1]);
        }
        execl(shell, shell, "-c", cmd, (char *) NULL);
        fprintf(stderr, "%s: %s: %s\n", progname, shell, strerror(errno));
        _exit(127);
    }
    free(shell);
    close(fds[1]);
    buf_init(&b);
    while ((n = read(fds[0], tmp, sizeof(tmp))) != 0) {
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        buf_addn(&b, tmp, (size_t) n);
    }
    close(fds[0]);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    *status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    if (b.s == NULL)
        return xstrdup("");
    while (b.len > 0 && (b.s[b.len - 1] == '\n' || b.s[b.len - 1] == '\r'))
        b.s[--b.len] = '\0';
    for (size_t i = 0; i < b.len; i++)
        if (b.s[i] == '\n' || b.s[i] == '\r')
            b.s[i] = ' ';
    return buf_take(&b);
}

/* ---- functions ---- */

typedef void (*func_t)(struct buf *out, char **args, int nargs);

struct func {
    const char *name;
    int min, max;               /* argument count; max 0 = unlimited */
    int lazy;                   /* arguments passed unexpanded */
    func_t fn;
};

static void f_subst(struct buf *out, char **a, int n)
{
    const char *t = a[2], *p;
    size_t flen = strlen(a[0]);

    (void) n;
    if (flen == 0) {
        buf_adds(out, t);
        buf_adds(out, a[1]);
        return;
    }
    while ((p = strstr(t, a[0])) != NULL) {
        buf_addn(out, t, (size_t) (p - t));
        buf_adds(out, a[1]);
        t = p + flen;
    }
    buf_adds(out, t);
}

static void f_patsubst(struct buf *out, char **a, int n)
{
    char *pat = trim(a[0]), *rep = trim(a[1]);

    (void) n;
    patsubst_into(out, pat, rep, a[2]);
    free(pat);
    free(rep);
}

static void f_strip(struct buf *out, char **a, int n)
{
    char *s = collapse(a[0]);

    (void) n;
    buf_adds(out, s);
    free(s);
}

static void f_findstring(struct buf *out, char **a, int n)
{
    (void) n;
    if (strstr(a[1], a[0]) != NULL)
        buf_adds(out, a[0]);
}

static int matches_any(struct words *pats, const char *w, size_t n)
{
    for (int i = 0; i < pats->n; i++)
        if (pattern_match(pats->w[i], w, n, NULL, NULL))
            return 1;
    return 0;
}

static void filter_common(struct buf *out, char **a, int keep)
{
    struct words pats = {0};
    const char *t = a[1], *w;
    size_t n;
    struct buf b;

    words_split(&pats, a[0]);
    buf_init(&b);
    while ((w = next_word(&t, &n)) != NULL)
        if (matches_any(&pats, w, n) == keep)
            buf_addword(&b, w, n);
    if (b.s)
        buf_adds(out, b.s);
    buf_free(&b);
    words_free(&pats);
}

static void f_filter(struct buf *out, char **a, int n)
{
    (void) n;
    filter_common(out, a, 1);
}

static void f_filter_out(struct buf *out, char **a, int n)
{
    (void) n;
    filter_common(out, a, 0);
}

static int cmp_str(const void *x, const void *y)
{
    return strcmp(*(char *const *) x, *(char *const *) y);
}

static void f_sort(struct buf *out, char **a, int n)
{
    struct words ws = {0};
    struct buf b;

    (void) n;
    words_split(&ws, a[0]);
    if (ws.n > 1)
        qsort(ws.w, (size_t) ws.n, sizeof(char *), cmp_str);
    buf_init(&b);
    for (int i = 0; i < ws.n; i++)
        if (i == 0 || strcmp(ws.w[i], ws.w[i - 1]) != 0)
            buf_addword(&b, ws.w[i], strlen(ws.w[i]));
    if (b.s)
        buf_adds(out, b.s);
    buf_free(&b);
    words_free(&ws);
}

static long num_arg(const char *fn, const char *s)
{
    char *t = trim(s), *end;
    long v = strtol(t, &end, 10);

    if (*t == '\0' || *end != '\0')
        fatal(cur_loc, "non-numeric first argument to '%s' function: '%s'", fn, t);
    free(t);
    return v;
}

static void f_word(struct buf *out, char **a, int n)
{
    long i = num_arg("word", a[0]), k = 0;
    const char *t = a[1], *w;
    size_t len;

    (void) n;
    if (i <= 0)
        fatal(cur_loc, "first argument to 'word' function must be greater than 0");
    while ((w = next_word(&t, &len)) != NULL)
        if (++k == i) {
            buf_addn(out, w, len);
            return;
        }
}

static void f_wordlist(struct buf *out, char **a, int n)
{
    long s = num_arg("wordlist", a[0]), e = num_arg("wordlist", a[1]), k = 0;
    const char *t = a[2], *w;
    size_t len;
    struct buf b;

    (void) n;
    if (s <= 0)
        fatal(cur_loc, "invalid first argument to 'wordlist' function: '%ld'", s);
    buf_init(&b);
    while ((w = next_word(&t, &len)) != NULL) {
        k++;
        if (k >= s && k <= e)
            buf_addword(&b, w, len);
    }
    if (b.s)
        buf_adds(out, b.s);
    buf_free(&b);
}

static void f_words(struct buf *out, char **a, int n)
{
    const char *t = a[0];
    size_t len;
    long k = 0;
    char num[24];

    (void) n;
    while (next_word(&t, &len) != NULL)
        k++;
    snprintf(num, sizeof(num), "%ld", k);
    buf_adds(out, num);
}

static void f_firstword(struct buf *out, char **a, int n)
{
    const char *t = a[0], *w;
    size_t len;

    (void) n;
    if ((w = next_word(&t, &len)) != NULL)
        buf_addn(out, w, len);
}

static void f_lastword(struct buf *out, char **a, int n)
{
    const char *t = a[0], *w, *last = NULL;
    size_t len, lastlen = 0;

    (void) n;
    while ((w = next_word(&t, &len)) != NULL) {
        last = w;
        lastlen = len;
    }
    if (last)
        buf_addn(out, last, lastlen);
}

/* Applies fn to each word of text, joining the results with spaces */
static void map_words(struct buf *out, const char *text, void (*fn)(struct buf *, const char *, size_t, const char *),
                      const char *arg)
{
    const char *w;
    size_t n;
    struct buf b, one;

    buf_init(&b);
    while ((w = next_word(&text, &n)) != NULL) {
        buf_init(&one);
        fn(&one, w, n, arg);
        if (one.len > 0)
            buf_addword(&b, one.s, one.len);
        buf_free(&one);
    }
    if (b.s)
        buf_adds(out, b.s);
    buf_free(&b);
}

static const char *last_slash(const char *w, size_t n)
{
    const char *s = NULL;

    for (size_t i = 0; i < n; i++)
        if (w[i] == '/')
            s = w + i;
    return s;
}

static void w_dir(struct buf *o, const char *w, size_t n, const char *arg)
{
    const char *s = last_slash(w, n);

    (void) arg;
    if (s == NULL)
        buf_adds(o, "./");
    else
        buf_addn(o, w, (size_t) (s - w) + 1);
}

static void w_notdir(struct buf *o, const char *w, size_t n, const char *arg)
{
    const char *s = last_slash(w, n);

    (void) arg;
    if (s == NULL)
        buf_addn(o, w, n);
    else
        buf_addn(o, s + 1, n - (size_t) (s + 1 - w));
}

/* Position of the suffix dot of w (after the last slash), or NULL */
static const char *suffix_dot(const char *w, size_t n)
{
    const char *s = last_slash(w, n), *dot = NULL;

    for (const char *p = s ? s + 1 : w; p < w + n; p++)
        if (*p == '.')
            dot = p;
    return dot;
}

static void w_suffix(struct buf *o, const char *w, size_t n, const char *arg)
{
    const char *d = suffix_dot(w, n);

    (void) arg;
    if (d)
        buf_addn(o, d, n - (size_t) (d - w));
}

static void w_basename(struct buf *o, const char *w, size_t n, const char *arg)
{
    const char *d = suffix_dot(w, n);

    (void) arg;
    buf_addn(o, w, d ? (size_t) (d - w) : n);
}

static void w_addsuffix(struct buf *o, const char *w, size_t n, const char *arg)
{
    buf_addn(o, w, n);
    buf_adds(o, arg);
}

static void w_addprefix(struct buf *o, const char *w, size_t n, const char *arg)
{
    buf_adds(o, arg);
    buf_addn(o, w, n);
}

static void abspath_of(struct buf *o, const char *w, size_t n)
{
    struct buf p;
    char cwd[PATH_MAX];
    char *s, *tok, *save = NULL;
    struct words parts = {0};

    buf_init(&p);
    if (n == 0)
        return;
    if (w[0] != '/') {
        if (getcwd(cwd, sizeof(cwd)) == NULL)
            strcpy(cwd, "/");
        buf_adds(&p, cwd);
        buf_addc(&p, '/');
    }
    buf_addn(&p, w, n);
    s = buf_take(&p);
    for (tok = strtok_r(s, "/", &save); tok != NULL; tok = strtok_r(NULL, "/", &save)) {
        if (strcmp(tok, ".") == 0)
            continue;
        if (strcmp(tok, "..") == 0) {
            if (parts.n > 0)
                free(parts.w[--parts.n]);
            continue;
        }
        words_add(&parts, tok);
    }
    if (parts.n == 0)
        buf_addc(o, '/');
    for (int i = 0; i < parts.n; i++) {
        buf_addc(o, '/');
        buf_adds(o, parts.w[i]);
    }
    words_free(&parts);
    free(s);
}

static void w_abspath(struct buf *o, const char *w, size_t n, const char *arg)
{
    (void) arg;
    abspath_of(o, w, n);
}

static void w_realpath(struct buf *o, const char *w, size_t n, const char *arg)
{
    char *name = xstrndup(w, n);
    char res[PATH_MAX];

    (void) arg;
    if (realpath(name, res) != NULL)
        buf_adds(o, res);
    free(name);
}

static void w_wildcard(struct buf *o, const char *w, size_t n, const char *arg)
{
    char *pat = xstrndup(w, n);
    glob_t g;

    (void) arg;
    if (strpbrk(pat, "*?[") == NULL) {
        struct stat st;

        if (stat(pat, &st) == 0)
            buf_adds(o, pat);
        free(pat);
        return;
    }
    memset(&g, 0, sizeof(g));
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            if (i > 0)
                buf_addc(o, ' ');
            buf_adds(o, g.gl_pathv[i]);
        }
    }
    globfree(&g);
    free(pat);
}

static void f_dir(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_dir, NULL); }
static void f_notdir(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_notdir, NULL); }
static void f_suffix(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_suffix, NULL); }
static void f_basename(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_basename, NULL); }
static void f_abspath(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_abspath, NULL); }
static void f_realpath(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_realpath, NULL); }
static void f_wildcard(struct buf *o, char **a, int n) { (void) n; map_words(o, a[0], w_wildcard, NULL); }

static void f_addsuffix(struct buf *o, char **a, int n)
{
    char *s = trim(a[0]);

    (void) n;
    map_words(o, a[1], w_addsuffix, s);
    free(s);
}

static void f_addprefix(struct buf *o, char **a, int n)
{
    char *s = trim(a[0]);

    (void) n;
    map_words(o, a[1], w_addprefix, s);
    free(s);
}

static void f_join(struct buf *o, char **a, int n)
{
    struct words x = {0}, y = {0};
    struct buf b;
    int max;

    (void) n;
    words_split(&x, a[0]);
    words_split(&y, a[1]);
    max = x.n > y.n ? x.n : y.n;
    buf_init(&b);
    for (int i = 0; i < max; i++) {
        if (b.len > 0)
            buf_addc(&b, ' ');
        if (i < x.n)
            buf_adds(&b, x.w[i]);
        if (i < y.n)
            buf_adds(&b, y.w[i]);
    }
    if (b.s)
        buf_adds(o, b.s);
    buf_free(&b);
    words_free(&x);
    words_free(&y);
}

static int nonblank(const char *s)
{
    for (; *s; s++)
        if (!is_ws((unsigned char) *s))
            return 1;
    return 0;
}

static void f_if(struct buf *o, char **a, int n)
{
    char *c = expand(a[0]);
    int t = nonblank(c);

    free(c);
    if (t)
        expand_into(o, a[1], strlen(a[1]));
    else if (n > 2)
        expand_into(o, a[2], strlen(a[2]));
}

static void f_or(struct buf *o, char **a, int n)
{
    for (int i = 0; i < n; i++) {
        char *v = expand(a[i]);

        if (nonblank(v)) {
            buf_adds(o, v);
            free(v);
            return;
        }
        free(v);
    }
}

static void f_and(struct buf *o, char **a, int n)
{
    char *v = NULL;

    for (int i = 0; i < n; i++) {
        free(v);
        v = expand(a[i]);
        if (!nonblank(v)) {
            free(v);
            return;
        }
    }
    if (v)
        buf_adds(o, v);
    free(v);
}

static void f_foreach(struct buf *o, char **a, int n)
{
    char *name = expand(a[0]), *list = expand(a[1]);
    char *vname = trim(name);
    struct scope sc = {0};
    const char *t = list, *w;
    size_t len;
    struct buf b;
    int first = 1;

    (void) n;
    buf_init(&b);
    scope_push(&sc);
    while ((w = next_word(&t, &len)) != NULL) {
        char *word = xstrndup(w, len), *r;

        scope_set(&sc, vname, word, F_SIMPLE);
        r = expand(a[2]);
        if (!first)
            buf_addc(&b, ' ');
        first = 0;
        buf_adds(&b, r);
        free(r);
        free(word);
    }
    scope_pop(&sc);
    scope_free(&sc);
    if (b.s)
        buf_adds(o, b.s);
    buf_free(&b);
    free(name);
    free(list);
    free(vname);
}

static const struct func *func_find(const char *name, size_t n);
static char **split_args(const char *s, size_t n, int max, int *count);

static void f_call(struct buf *o, char **a, int n)
{
    char *name = trim(a[0]);
    const struct func *fn = func_find(name, strlen(name));
    struct var *v;
    struct scope sc = {0};
    char num[16];

    if (fn != NULL) {
        /* $(call builtin,args...) runs the function */
        struct buf args;
        char **fa;
        int cnt;

        buf_init(&args);
        for (int i = 1; i < n; i++) {
            if (i > 1)
                buf_addc(&args, ',');
            buf_adds(&args, a[i]);
        }
        fa = split_args(args.s ? args.s : "", args.len, fn->max, &cnt);
        if (cnt >= fn->min)
            fn->fn(o, fa, cnt);
        for (int i = 0; i < cnt; i++)
            free(fa[i]);
        free(fa);
        buf_free(&args);
        free(name);
        return;
    }
    v = var_lookup(name);
    if (v == NULL) {
        free(name);
        return;
    }
    sc.call_frame = 1;
    for (int i = 0; i < n; i++) {
        snprintf(num, sizeof(num), "%d", i);
        scope_set(&sc, num, i == 0 ? name : a[i], F_SIMPLE);
    }
    {
        /* Recursion through $(call) is allowed (it ends on the arguments) */
        char *body = xstrdup(v->value);

        scope_push(&sc);
        expand_into(o, body, strlen(body));
        scope_pop(&sc);
        free(body);
    }
    scope_free(&sc);
    free(name);
}

static void f_value(struct buf *o, char **a, int n)
{
    char *name = trim(a[0]);
    struct var *v = var_lookup(name);

    (void) n;
    if (v)
        buf_adds(o, v->value);
    free(name);
}

static void f_eval(struct buf *o, char **a, int n)
{
    (void) o;
    (void) n;
    read_buffer(a[0], cur_loc ? cur_loc->file : "<eval>");
}

static void f_origin(struct buf *o, char **a, int n)
{
    char *name = trim(a[0]);
    struct var *v;
    struct buf tmp;

    (void) n;
    buf_init(&tmp);
    if (auto_var(&tmp, name))
        buf_adds(o, "automatic");
    else if ((v = var_lookup(name)) != NULL)
        buf_adds(o, origin_name(v->origin));
    else
        buf_adds(o, "undefined");
    buf_free(&tmp);
    free(name);
}

static void f_flavor(struct buf *o, char **a, int n)
{
    char *name = trim(a[0]);
    struct var *v = var_lookup(name);

    (void) n;
    buf_adds(o, v == NULL ? "undefined" : v->flavor == F_SIMPLE ? "simple" : "recursive");
    free(name);
}

static void f_shell(struct buf *o, char **a, int n)
{
    int status;
    char *r = run_shell_capture(a[0], &status);
    char st[16];

    (void) n;
    snprintf(st, sizeof(st), "%d", status);
    var_set(".SHELLSTATUS", st, O_AUTOMATIC, F_SIMPLE);
    buf_adds(o, r);
    free(r);
}

static void f_info(struct buf *o, char **a, int n)
{
    (void) o;
    (void) n;
    printf("%s\n", a[0]);
    fflush(stdout);
}

static void f_warning(struct buf *o, char **a, int n)
{
    (void) o;
    (void) n;
    fflush(stdout);
    if (cur_loc && cur_loc->file)
        fprintf(stderr, "%s:%d: %s\n", cur_loc->file, cur_loc->line, a[0]);
    else
        fprintf(stderr, "%s\n", a[0]);
}

static void f_error(struct buf *o, char **a, int n)
{
    (void) o;
    (void) n;
    fatal(cur_loc, "%s", a[0]);
}

static void f_file(struct buf *o, char **a, int n)
{
    char *spec = trim(a[0]);
    const char *mode = "w", *name = spec;
    FILE *f;

    if (strncmp(spec, ">>", 2) == 0) {
        mode = "a";
        name = spec + 2;
    } else if (spec[0] == '>') {
        name = spec + 1;
    } else if (spec[0] == '<') {
        mode = "r";
        name = spec + 1;
    } else {
        fatal(cur_loc, "file: invalid file operation: %s", spec);
    }
    while (is_ws((unsigned char) *name))
        name++;
    f = fopen(name, mode);
    if (f == NULL)
        fatal(cur_loc, "open: %s: %s", name, strerror(errno));
    if (*mode == 'r') {
        char tmp[512];
        size_t r;
        size_t start = o->len;

        while ((r = fread(tmp, 1, sizeof(tmp), f)) > 0)
            buf_addn(o, tmp, r);
        if (o->len > start && o->s[o->len - 1] == '\n')
            o->s[--o->len] = '\0';
    } else if (n > 1) {
        fputs(a[1], f);
        if (a[1][0] == '\0' || a[1][strlen(a[1]) - 1] != '\n')
            fputc('\n', f);
    }
    fclose(f);
    free(spec);
}

static const struct func funcs[] = {
    {"subst", 3, 3, 0, f_subst},
    {"patsubst", 3, 3, 0, f_patsubst},
    {"strip", 1, 1, 0, f_strip},
    {"findstring", 2, 2, 0, f_findstring},
    {"filter", 2, 2, 0, f_filter},
    {"filter-out", 2, 2, 0, f_filter_out},
    {"sort", 1, 1, 0, f_sort},
    {"word", 2, 2, 0, f_word},
    {"wordlist", 3, 3, 0, f_wordlist},
    {"words", 1, 1, 0, f_words},
    {"firstword", 1, 1, 0, f_firstword},
    {"lastword", 1, 1, 0, f_lastword},
    {"dir", 1, 1, 0, f_dir},
    {"notdir", 1, 1, 0, f_notdir},
    {"suffix", 1, 1, 0, f_suffix},
    {"basename", 1, 1, 0, f_basename},
    {"addsuffix", 2, 2, 0, f_addsuffix},
    {"addprefix", 2, 2, 0, f_addprefix},
    {"join", 2, 2, 0, f_join},
    {"wildcard", 1, 1, 0, f_wildcard},
    {"realpath", 1, 1, 0, f_realpath},
    {"abspath", 1, 1, 0, f_abspath},
    {"if", 2, 3, 1, f_if},
    {"or", 1, 0, 1, f_or},
    {"and", 1, 0, 1, f_and},
    {"foreach", 3, 3, 1, f_foreach},
    {"call", 1, 0, 0, f_call},
    {"value", 1, 1, 0, f_value},
    {"eval", 1, 1, 0, f_eval},
    {"origin", 1, 1, 0, f_origin},
    {"flavor", 1, 1, 0, f_flavor},
    {"shell", 1, 1, 0, f_shell},
    {"info", 1, 1, 0, f_info},
    {"warning", 1, 1, 0, f_warning},
    {"error", 1, 1, 0, f_error},
    {"file", 1, 2, 0, f_file},
};

static const struct func *func_find(const char *name, size_t n)
{
    for (size_t i = 0; i < sizeof(funcs) / sizeof(funcs[0]); i++)
        if (strlen(funcs[i].name) == n && strncmp(funcs[i].name, name, n) == 0)
            return &funcs[i];
    return NULL;
}

/* Splits at top-level commas; the max-th argument takes the rest */
static char **split_args(const char *s, size_t n, int max, int *count)
{
    char **args = NULL;
    int cnt = 0, depth = 0;
    const char *start = s, *end = s + n;

    for (const char *p = s; ; p++) {
        if (p == end || (*p == ',' && depth == 0 && (max == 0 || cnt + 1 < max))) {
            args = xrealloc(args, sizeof(char *) * (size_t) (cnt + 2));
            args[cnt++] = xstrndup(start, (size_t) (p - start));
            if (p == end)
                break;
            start = p + 1;
            continue;
        }
        if (*p == '(' || *p == '{')
            depth++;
        else if ((*p == ')' || *p == '}') && depth > 0)
            depth--;
    }
    args[cnt] = NULL;
    *count = cnt;
    return args;
}

static void call_func(struct buf *out, const struct func *fn, const char *args, size_t n)
{
    int cnt;
    char **a = split_args(args, n, fn->max, &cnt);

    if (cnt < fn->min)
        fatal(cur_loc, "insufficient number of arguments (%d) to function '%s'", cnt, fn->name);
    if (!fn->lazy)
        for (int i = 0; i < cnt; i++) {
            char *e = expand(a[i]);

            free(a[i]);
            a[i] = e;
        }
    fn->fn(out, a, cnt);
    for (int i = 0; i < cnt; i++)
        free(a[i]);
    free(a);
}

/* Contents of $(...) or ${...} */
static void expand_ref(struct buf *out, const char *s, size_t n)
{
    size_t i = 0;
    const char *colon = NULL, *eq = NULL;
    int depth = 0;
    char *name;

    while (i < n && ((s[i] >= 'a' && s[i] <= 'z') || s[i] == '-'))
        i++;
    if (i > 0 && i < n && (s[i] == ' ' || s[i] == '\t')) {
        const struct func *fn = func_find(s, i);

        if (fn != NULL) {
            while (i < n && is_ws((unsigned char) s[i]))
                i++;
            call_func(out, fn, s + i, n - i);
            return;
        }
    }
    /* Substitution reference $(var:a=b) */
    for (size_t k = 0; k < n; k++) {
        char c = s[k];

        if (c == '(' || c == '{')
            depth++;
        else if (c == ')' || c == '}')
            depth--;
        else if (depth == 0 && c == ':' && colon == NULL)
            colon = s + k;
        else if (depth == 0 && c == '=' && colon != NULL) {
            eq = s + k;
            break;
        }
    }
    if (colon != NULL && eq != NULL) {
        char *vn = expandn(s, (size_t) (colon - s));
        char *from = expandn(colon + 1, (size_t) (eq - colon - 1));
        char *to = expandn(eq + 1, (size_t) (s + n - eq - 1));
        struct buf val;

        buf_init(&val);
        var_into(&val, vn);
        if (strchr(from, '%') != NULL) {
            patsubst_into(out, from, to, val.s ? val.s : "");
        } else {
            char *pf = xmalloc(strlen(from) + 2), *pt = xmalloc(strlen(to) + 2);

            sprintf(pf, "%%%s", from);
            sprintf(pt, "%%%s", to);
            patsubst_into(out, pf, pt, val.s ? val.s : "");
            free(pf);
            free(pt);
        }
        buf_free(&val);
        free(vn);
        free(from);
        free(to);
        return;
    }
    name = expandn(s, n);
    var_into(out, name);
    free(name);
}

void expand_into(struct buf *out, const char *s, size_t n)
{
    const char *end = s + n;

    if (out->s == NULL)
        buf_adds(out, "");
    while (s < end) {
        const char *d = memchr(s, '$', (size_t) (end - s));

        if (d == NULL) {
            buf_addn(out, s, (size_t) (end - s));
            return;
        }
        buf_addn(out, s, (size_t) (d - s));
        if (d + 1 >= end)
            return;
        if (d[1] == '$') {
            buf_addc(out, '$');
            s = d + 2;
        } else if (d[1] == '(' || d[1] == '{') {
            const char *close = find_close_n(d + 1, end);

            if (close == NULL)
                fatal(cur_loc, "unterminated variable reference");
            expand_ref(out, d + 2, (size_t) (close - d - 2));
            s = close + 1;
        } else {
            char name[2] = { d[1], '\0' };

            var_into(out, name);
            s = d + 2;
        }
    }
}
