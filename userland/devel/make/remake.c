/* make: dependency walk and recipe execution */
#include "make.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>
#include <sys/stat.h>
#include <sys/wait.h>

int dry_run, question, touch_mode, keep_going, ignore_errors, silent_mode, always_make, print_dirs;
int question_failed;
static int commands_run;

extern char **environ;

/* ---- target-specific variables ---- */

static void apply_tvar(struct scope *sc, struct tvar *tv)
{
    struct var *g = var_global(tv->name), *outer;
    char *val;

    if (g != NULL && g->origin >= O_CMDLINE && !tv->override)
        return;
    switch (tv->op) {
    case ':':
        val = expand(tv->value);
        scope_set(sc, tv->name, val, F_SIMPLE);
        free(val);
        break;
    case '!': {
        int st;
        char *cmd = expand(tv->value);

        val = run_shell_capture(cmd, &st);
        scope_set(sc, tv->name, val, F_SIMPLE);
        free(val);
        free(cmd);
        break;
    }
    case '?':
        if (var_lookup(tv->name) == NULL)
            scope_set(sc, tv->name, tv->value, F_RECURSIVE);
        break;
    case '+':
        outer = var_lookup(tv->name);
        if (outer == NULL) {
            scope_set(sc, tv->name, tv->value, F_RECURSIVE);
        } else {
            struct buf b;
            enum flavor f = outer->flavor;

            buf_init(&b);
            buf_adds(&b, outer->value);
            val = f == F_SIMPLE ? expand(tv->value) : xstrdup(tv->value);
            if (b.len > 0 && *val)
                buf_addc(&b, ' ');
            buf_adds(&b, val);
            free(val);
            scope_set(sc, tv->name, b.s ? b.s : "", f);
            buf_free(&b);
        }
        break;
    default:
        scope_set(sc, tv->name, tv->value, F_RECURSIVE);
        break;
    }
}

static struct scope *new_scope(struct scope *parent)
{
    struct scope *sc = xmalloc(sizeof(*sc));

    memset(sc, 0, sizeof(*sc));
    sc->parent = parent;
    cur_scope = sc;
    return sc;
}

static struct scope *target_scope(struct file *f, struct scope *parent)
{
    struct scope *sc = NULL;
    struct scope *saved = cur_scope;

    cur_scope = parent;
    for (struct patvar *pv = patvars; pv != NULL; pv = pv->next)
        if (pattern_match(pv->pattern, f->name, strlen(f->name), NULL, NULL)) {
            if (sc == NULL)
                sc = new_scope(parent);
            for (struct tvar *tv = pv->tvars; tv != NULL; tv = tv->next)
                apply_tvar(sc, tv);
        }
    if (f->tvars != NULL) {
        if (sc == NULL)
            sc = new_scope(parent);
        for (struct tvar *tv = f->tvars; tv != NULL; tv = tv->next)
            apply_tvar(sc, tv);
    }
    cur_scope = saved;
    return sc;
}

/* ---- running commands ---- */

static volatile sig_atomic_t got_signal;
static struct file *cur_target;
static int cur_target_existed;
static time_t cur_target_mtime;

static void on_signal(int sig)
{
    got_signal = sig;
}

void install_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
}

static void delete_target(struct file *f, int existed, time_t mtime)
{
    struct stat st;

    if (f == NULL || f->precious || f->phony || f->member != NULL || dry_run || touch_mode)
        return;
    if (stat(f->name, &st) == 0 && S_ISREG(st.st_mode) && (!existed || st.st_mtime != mtime)) {
        fflush(stdout);
        msg_prefix();
        fprintf(stderr, "*** Deleting file '%s'\n", f->name);
        unlink(f->name);
    }
}

static void check_signal(void)
{
    int sig = got_signal;

    if (sig == 0)
        return;
    delete_target(cur_target, cur_target_existed, cur_target_mtime);
    signal(sig, SIG_DFL);
    fflush(stdout);
    raise(sig);
    die_exit(2);
}

static int is_builtin(const char *w, size_t n)
{
    static const char *const builtins[] = {
        "cd", "export", "exit", "set", "unset", ".", ":", "eval", "exec", "source", "if", "for",
        "while", "case", "until", "alias", "unalias", "read", "return", "shift", "trap", "ulimit",
        "umask", "wait", "break", "continue", "readonly", "local", "type", "command", "hash",
        "getopts", "jobs", "fg", "bg", "times", "!", "{", "}", NULL,
    };

    for (int i = 0; builtins[i]; i++)
        if (strlen(builtins[i]) == n && strncmp(builtins[i], w, n) == 0)
            return 1;
    return 0;
}

/* Commands without shell syntax are executed directly (no shell needed) */
static char **simple_argv(const char *cmd)
{
    struct words ws = {0};
    const char *t = cmd, *w;
    size_t n;

    if (strpbrk(cmd, "\"'\\$;&|<>(){}*?[]~#`!\n^") != NULL)
        return NULL;
    w = next_word(&t, &n);
    if (w == NULL || is_builtin(w, n) || memchr(w, '=', n) != NULL)
        return NULL;
    words_split(&ws, cmd);
    return ws.w;
}

/* ":", "true" and "false" with plain arguments: their status without a shell */
static int trivial_command(const char *cmd)
{
    const char *t = cmd, *w;
    size_t n;

    if (strpbrk(cmd, "\"'\\$;&|<>(){}*?[]~#`!\n^") != NULL)
        return -1;
    w = next_word(&t, &n);
    if (w == NULL)
        return 0;
    if ((n == 1 && *w == ':') || (n == 4 && strncmp(w, "true", 4) == 0))
        return 0;
    if (n == 5 && strncmp(w, "false", 5) == 0)
        return 1;
    return -1;
}

int run_command(const char *cmd, int *status)
{
    char **env, *shell, **argv;
    pid_t pid;
    int st = 0, trivial = trivial_command(cmd);

    if (trivial >= 0) {
        *status = trivial << 8;
        return 0;
    }
    env = var_make_env();
    shell = var_value("SHELL");
    argv = simple_argv(cmd);

    if (*shell == '\0') {
        free(shell);
        shell = xstrdup("/bin/sh");
    }
    fflush(stdout);
    fflush(stderr);
    pid = fork();
    if (pid < 0) {
        error(NULL, "fork: %s", strerror(errno));
        *status = 127 << 8;
        return -1;
    }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        environ = env;
        if (argv != NULL) {
            execvp(argv[0], argv);
            if (errno != ENOENT) {
                fprintf(stderr, "%s: %s: %s\n", progname, argv[0], strerror(errno));
                _exit(126);
            }
            if (access(shell, X_OK) != 0) {
                fprintf(stderr, "%s: %s: %s\n", progname, argv[0], strerror(ENOENT));
                _exit(127);
            }
        }
        execl(shell, shell, posix_mode ? "-ec" : "-c", cmd, (char *) NULL);
        fprintf(stderr, "%s: %s: %s\n", progname, shell, strerror(errno));
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR) {
            st = 127 << 8;
            break;
        }
    }
    for (int i = 0; env[i]; i++)
        free(env[i]);
    free(env);
    if (argv != NULL) {
        for (int i = 0; argv[i]; i++)
            free(argv[i]);
        free(argv);
    }
    free(shell);
    *status = st;
    return 0;
}

static void report_failure(struct file *f, struct recipe *r, int lineno, int st, int ignored)
{
    char where[512];

    fflush(stdout);
    if (r->loc.file != NULL)
        snprintf(where, sizeof(where), "%s:%d: %s", r->loc.file, lineno, f->name);
    else
        snprintf(where, sizeof(where), "%s", f->name);
    msg_prefix();
    if (WIFSIGNALED(st))
        fprintf(stderr, "%s[%s] %s%s\n", ignored ? "" : "*** ", where, strsignal(WTERMSIG(st)),
                ignored ? " (ignored)" : "");
    else
        fprintf(stderr, "%s[%s] Error %d%s\n", ignored ? "" : "*** ", where, WEXITSTATUS(st),
                ignored ? " (ignored)" : "");
}

/* Splits an expanded recipe line at newlines not escaped by a backslash */
static void split_lines(struct words *out, const char *s)
{
    const char *start = s;

    for (const char *p = s; ; p++) {
        if (*p == '\0' || (*p == '\n' && (p == s || p[-1] != '\\'))) {
            char *l = xstrndup(start, (size_t) (p - start));

            words_add(out, l);
            free(l);
            if (*p == '\0')
                break;
            start = p + 1;
        }
    }
}

static int run_recipe(struct file *f, struct recipe *r, struct autovars *av)
{
    struct words lines = {0};
    int *linenos = NULL, *forced = NULL, nl;
    struct autovars *saved = cur_auto;
    struct loc *saved_loc = cur_loc;
    struct loc l;
    int failed = 0;

    l.file = r->loc.file;
    cur_auto = av;
    cur_loc = &l;
    for (int i = 0; i < r->n; i++) {
        char *e;
        int force = strstr(r->lines[i], "$(MAKE)") != NULL || strstr(r->lines[i], "${MAKE}") != NULL;
        int before = lines.n;

        l.line = r->linenos[i];
        e = expand(r->lines[i]);
        split_lines(&lines, e);
        free(e);
        linenos = xrealloc(linenos, sizeof(int) * (size_t) (lines.n + 1));
        forced = xrealloc(forced, sizeof(int) * (size_t) (lines.n + 1));
        for (int k = before; k < lines.n; k++) {
            linenos[k] = r->linenos[i];
            forced[k] = force;
        }
    }
    nl = lines.n;
    cur_auto = saved;
    cur_loc = saved_loc;

    if (oneshell && nl > 1) {
        struct buf all;

        buf_init(&all);
        for (int i = 0; i < nl; i++) {
            const char *p = lines.w[i];

            if (i > 0) {
                /* Prefixes are only honored on the first line */
                while (*p == '@' || *p == '-' || *p == '+' || *p == ' ' || *p == '\t')
                    p++;
                buf_addc(&all, '\n');
            }
            buf_adds(&all, p);
            forced[0] |= forced[i];
        }
        words_free(&lines);
        words_add(&lines, all.s);
        buf_free(&all);
        nl = 1;
    }

    cur_target = f;
    file_mtime(f);
    cur_target_existed = f->exists;
    cur_target_mtime = f->mtime;
    for (int i = 0; i < nl && !failed; i++) {
        const char *p = lines.w[i];
        int silent = silent_mode || silent_all || f->silent, ign = ignore_errors || ignore_all || f->ignore;
        int force = forced[i], st;

        for (;; p++) {
            if (*p == '@')
                silent = 1;
            else if (*p == '-')
                ign = 1;
            else if (*p == '+')
                force = 1;
            else if (*p != ' ' && *p != '\t')
                break;
        }
        if (*p == '\0')
            continue;
        if (dry_run || !silent) {
            printf("%s\n", p);
            fflush(stdout);
        }
        commands_run++;
        if (dry_run && !force)
            continue;
        run_command(p, &st);
        check_signal();
        if (st != 0) {
            report_failure(f, r, linenos[i], st, ign);
            if (!ign) {
                failed = 1;
                if (delete_on_error)
                    delete_target(f, cur_target_existed, cur_target_mtime);
            }
        }
    }
    cur_target = NULL;
    words_free(&lines);
    free(linenos);
    free(forced);
    return failed;
}

/* ---- dependency walk ---- */

static char *dep_names(struct dep *d)
{
    struct buf b;

    buf_init(&b);
    buf_adds(&b, "");
    for (; d != NULL; d = d->next)
        buf_addword(&b, d->file->name, strlen(d->file->name));
    return buf_take(&b);
}

static char *explicit_stem(struct file *f)
{
    const char *name = f->member ? f->member : f->name;
    size_t n = strlen(name);

    if (f->stem != NULL)
        return xstrdup(f->stem);
    for (int i = 0; i < suffixes.n; i++) {
        size_t sl = strlen(suffixes.w[i]);

        if (n > sl && strcmp(name + n - sl, suffixes.w[i]) == 0)
            return xstrndup(name, n - sl);
    }
    return xstrdup("");
}

static int prereq_newer(struct file *f, struct file *d)
{
    file_mtime(d);
    return d->updated || !f->exists || (d->exists && d->mtime > f->mtime);
}

static int touch_file(struct file *f)
{
    const char *name = f->arch ? f->arch : f->name;

    if (!silent_mode) {
        printf("touch %s\n", name);
        fflush(stdout);
    }
    if (utime(name, NULL) < 0) {
        int fd = open(name, O_WRONLY | O_CREAT, 0666);

        if (fd < 0) {
            error(NULL, "touch: %s: %s", name, strerror(errno));
            return 1;
        }
        close(fd);
    }
    file_invalidate(f);
    return 0;
}

static int execute(struct file *f, struct recipe *r, struct dep *deps, struct dep *oo, const char *newer)
{
    struct autovars av;
    char *stem;
    int failed;

    if (question) {
        question_failed = 1;
        commands_run++;
        return 0;
    }
    if (touch_mode) {
        if (f->phony)
            return 0;
        commands_run++;
        return touch_file(f);
    }
    stem = explicit_stem(f);
    av.at = f->arch ? f->arch : f->name;
    av.pct = f->member ? f->member : "";
    av.lt = deps ? deps->file->name : "";
    av.star = stem;
    av.hat = dep_names(deps);
    av.plus = av.hat;
    av.qmark = (char *) newer;
    av.bar = dep_names(oo);
    failed = run_recipe(f, r, &av);
    free(av.hat);
    free(av.bar);
    free(stem);
    file_invalidate(f);
    return failed;
}

static int build(struct file *f, struct file *parent, struct scope *pscope);

static int build_deps(struct file *f, struct dep *d, struct scope *sc)
{
    int failed = 0;

    for (; d != NULL; d = d->next)
        if (build(d->file, f, sc)) {
            failed = 1;
            if (!keep_going)
                break;
        }
    return failed;
}

static int build_double_colon(struct file *f, struct scope *sc)
{
    int failed = 0;

    for (struct dcrule *dc = f->dc; dc != NULL; dc = dc->next) {
        int must = !f->exists || dc->deps == NULL || always_make;
        struct buf newer;

        if (build_deps(f, dc->deps, sc)) {
            failed = 1;
            if (!keep_going)
                break;
            continue;
        }
        buf_init(&newer);
        buf_adds(&newer, "");
        for (struct dep *d = dc->deps; d != NULL; d = d->next)
            if (prereq_newer(f, d->file)) {
                must = 1;
                buf_addword(&newer, d->file->name, strlen(d->file->name));
            }
        if (must) {
            f->updated = 1;
            if (dc->recipe != NULL && dc->recipe->n > 0 && execute(f, dc->recipe, dc->deps, NULL, newer.s))
                failed = 1;
        }
        buf_free(&newer);
        if (failed && !keep_going)
            break;
    }
    return failed;
}

static int build(struct file *f, struct file *parent, struct scope *pscope)
{
    struct scope *saved = cur_scope, *sc;
    int failed = 0, must;
    struct buf newer;

    if (f->state == S_DONE)
        return f->failed;
    if (f->state == S_RUNNING) {
        fflush(stdout);
        msg_prefix();
        fprintf(stderr, "Circular %s <- %s dependency dropped.\n", parent ? parent->name : "", f->name);
        return 0;
    }
    f->state = S_RUNNING;
    file_mtime(f);
    if (f->recipe == NULL && f->dc == NULL && !f->phony)
        find_implicit(f, 0);
    sc = target_scope(f, pscope);
    cur_scope = sc ? sc : pscope;
    buf_init(&newer);
    buf_adds(&newer, "");

    if (f->dc != NULL) {
        failed = build_double_colon(f, cur_scope);
        goto done;
    }
    failed = build_deps(f, f->deps, cur_scope);
    if (!failed || keep_going)
        failed |= build_deps(f, f->oo, cur_scope);
    if (failed) {
        if (keep_going && parent == NULL) {
            msg_prefix();
            fprintf(stderr, "Target '%s' not remade because of errors.\n", f->name);
        }
        goto done;
    }
    file_mtime(f);
    if (!f->exists && f->recipe == NULL && f->deps == NULL && !f->is_target && !f->phony) {
        if (default_recipe != NULL && default_recipe->n > 0) {
            f->recipe = default_recipe;
        } else {
            fflush(stdout);
            msg_prefix();
            if (parent != NULL)
                fprintf(stderr, "*** No rule to make target '%s', needed by '%s'.", f->name, parent->name);
            else
                fprintf(stderr, "*** No rule to make target '%s'.", f->name);
            if (!keep_going) {
                fputs("  Stop.\n", stderr);
                die_exit(2);
            }
            fputc('\n', stderr);
            failed = 1;
            goto done;
        }
    }
    must = f->phony || !f->exists || always_make;
    for (struct dep *d = f->deps; d != NULL; d = d->next)
        if (prereq_newer(f, d->file)) {
            must = 1;
            buf_addword(&newer, d->file->name, strlen(d->file->name));
        }
    if (f->oldfile)
        must = 0;
    if (!must)
        goto done;
    f->updated = 1;
    if (f->recipe == NULL || f->recipe->n == 0)
        goto done;
    failed = execute(f, f->recipe, f->deps, f->oo, newer.s);
done:
    buf_free(&newer);
    cur_scope = saved;
    if (sc != NULL) {
        scope_free(sc);
        free(sc);
    }
    f->state = S_DONE;
    f->failed = failed;
    return failed;
}

int build_goal(struct file *f)
{
    int before = commands_run;
    int failed = build(f, NULL, NULL);

    if (!failed && before == commands_run && !question && !silent_mode) {
        if (makelevel > 0)
            printf("%s[%d]: ", progname, makelevel);
        else
            printf("%s: ", progname);
        if (f->recipe != NULL && f->recipe->n > 0 && !f->phony)
            printf("'%s' is up to date.\n", f->name);
        else
            printf("Nothing to be done for '%s'.\n", f->name);
        fflush(stdout);
    }
    return failed;
}
