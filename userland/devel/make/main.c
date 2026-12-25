/*
 * make - maintain program dependencies
 *
 * POSIX make (macros, inference rules, special targets, -einkpqrSst) with
 * the commonly used GNU extensions: pattern and static pattern rules,
 * := ::= ?= += != assignments, conditionals, define, include/-include,
 * target-specific variables, order-only prerequisites and functions
 * ($(wildcard) $(patsubst) $(foreach) $(call) $(shell) ...).
 * Jobs run serially (-j is accepted and ignored).
 */
#include "make.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define MAKE_VERSION "1.0"

extern char **environ;

static struct words makefiles, goals, cmdvars, dirs, oldfiles;
static int no_builtin, print_db, no_print_dir;

static void usage(FILE *f)
{
    fprintf(f,
        "Usage: make [options] [target...] [name=value...]\n"
        "  -f file     read file as a makefile (repeatable, - = stdin)\n"
        "  -C dir      change to dir before doing anything\n"
        "  -n          print the commands without running them\n"
        "  -s          silent: don't echo commands\n"
        "  -k          keep going after errors (-S cancels)\n"
        "  -i          ignore command errors\n"
        "  -t          touch targets instead of remaking them\n"
        "  -q          question: exit 1 if something needs remaking\n"
        "  -p          print the macro and rule database\n"
        "  -e          environment overrides makefile macros\n"
        "  -r          no built-in rules\n"
        "  -B          remake everything\n"
        "  -I dir      search dir for included makefiles\n"
        "  -o file     treat file as old, never remake it\n"
        "  -j [n]      accepted, jobs run serially\n"
        "  -w          print the working directory\n"
        "  --version   print the version\n");
}

static void bad_usage(const char *fmt, const char *arg)
{
    fprintf(stderr, "%s: ", progname);
    fprintf(stderr, fmt, arg);
    fputc('\n', stderr);
    usage(stderr);
    exit(2);
}

/* Option letters propagated through MAKEFLAGS */
static char flag_letters[16];

static void set_flag(char c)
{
    if (strchr(flag_letters, c) == NULL && strlen(flag_letters) < sizeof(flag_letters) - 1) {
        size_t n = strlen(flag_letters);

        flag_letters[n] = c;
        flag_letters[n + 1] = '\0';
    }
}

static void clear_flag(char c)
{
    char *p = strchr(flag_letters, c);

    if (p != NULL)
        memmove(p, p + 1, strlen(p));
}

/* Applies a single-letter option; returns 1 if arg was consumed */
static int option(char c, const char *arg, int from_env)
{
    switch (c) {
    case 'e': env_overrides = 1; set_flag('e'); return 0;
    case 'i': ignore_errors = 1; set_flag('i'); return 0;
    case 'k': keep_going = 1; set_flag('k'); return 0;
    case 'S': keep_going = 0; clear_flag('k'); return 0;
    case 'n': dry_run = 1; set_flag('n'); return 0;
    case 'p': print_db = 1; return 0;
    case 'q': question = 1; set_flag('q'); return 0;
    case 'r': no_builtin = 1; set_flag('r'); return 0;
    case 's': silent_mode = 1; set_flag('s'); return 0;
    case 't': touch_mode = 1; set_flag('t'); return 0;
    case 'B': always_make = 1; set_flag('B'); return 0;
    case 'w': print_dirs = 1; return 0;
    case 'd': return 0;
    case 'h': usage(stdout); exit(0);
    case 'v': printf("butos make %s (POSIX make with GNU extensions)\n", MAKE_VERSION); exit(0);
    case 'f':
        if (arg == NULL)
            bad_usage("option requires an argument -- '%s'", "f");
        if (!from_env)
            words_add(&makefiles, arg);
        return 1;
    case 'C':
        if (arg == NULL)
            bad_usage("option requires an argument -- '%s'", "C");
        if (!from_env)
            words_add(&dirs, arg);
        return 1;
    case 'I':
        if (arg == NULL)
            bad_usage("option requires an argument -- '%s'", "I");
        words_add(&include_dirs, arg);
        return 1;
    case 'o':
    case 'W':
        if (arg == NULL)
            bad_usage("option requires an argument -- '%c'", c == 'o' ? "o" : "W");
        if (c == 'o')
            words_add(&oldfiles, arg);
        return 1;
    case 'j':
    case 'l':
        /* Optional numeric argument */
        return arg != NULL && arg[0] >= '0' && arg[0] <= '9';
    default: {
        char s[2] = { c, '\0' };

        bad_usage("invalid option -- '%s'", s);
        return 0;
    }
    }
}

static const struct {
    const char *name;
    char c;
} long_opts[] = {
    {"file", 'f'}, {"makefile", 'f'}, {"directory", 'C'}, {"jobs", 'j'}, {"load-average", 'l'},
    {"keep-going", 'k'}, {"no-keep-going", 'S'}, {"stop", 'S'}, {"dry-run", 'n'},
    {"just-print", 'n'}, {"recon", 'n'}, {"silent", 's'}, {"quiet", 's'}, {"question", 'q'},
    {"touch", 't'}, {"ignore-errors", 'i'}, {"environment-overrides", 'e'},
    {"no-builtin-rules", 'r'}, {"print-data-base", 'p'}, {"always-make", 'B'}, {"help", 'h'},
    {"version", 'v'}, {"print-directory", 'w'}, {"include-dir", 'I'}, {"old-file", 'o'},
    {"assume-old", 'o'}, {"what-if", 'W'}, {"new-file", 'W'}, {"debug", 'd'},
};

static int long_option(const char *a, const char *next, int from_env)
{
    const char *eq = strchr(a, '=');
    size_t n = eq ? (size_t) (eq - a) : strlen(a);

    if (n == 19 && strncmp(a, "no-print-directory", 18) == 0)
        n = 18;
    if (strncmp(a, "no-print-directory", n) == 0 && n == 18) {
        no_print_dir = 1;
        return 0;
    }
    if (strncmp(a, "no-builtin-variables", n) == 0 && n == 20)
        return 0;
    for (size_t i = 0; i < sizeof(long_opts) / sizeof(long_opts[0]); i++)
        if (strlen(long_opts[i].name) == n && strncmp(long_opts[i].name, a, n) == 0) {
            char c = long_opts[i].c;

            if (eq != NULL) {
                option(c, eq + 1, from_env);
                return 0;
            }
            if (strchr("fCIoW", c) != NULL)
                return option(c, next, from_env);
            return option(c, NULL, from_env) && 0;
        }
    bad_usage("unrecognized option '--%s'", a);
    return 0;
}

static int looks_like_assignment(const char *a)
{
    const char *eq = strchr(a, '=');

    if (eq == NULL || eq == a)
        return 0;
    for (const char *p = a; p < eq; p++)
        if (is_ws((unsigned char) *p))
            return 0;
    return 1;
}

/* Parses command line (or MAKEFLAGS) words */
static void parse_args(int argc, char **argv, int from_env)
{
    int opts_done = 0;

    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];

        if (!opts_done && a[0] == '-' && a[1] != '\0') {
            if (strcmp(a, "--") == 0) {
                opts_done = 1;
                continue;
            }
            if (a[1] == '-') {
                if (long_option(a + 2, i + 1 < argc ? argv[i + 1] : NULL, from_env))
                    i++;
                continue;
            }
            for (int j = 1; a[j]; j++) {
                char c = a[j];

                if (strchr("fCIoWjl", c) != NULL) {
                    const char *arg = a[j + 1] ? a + j + 1 : NULL;
                    int next_used = 0;

                    if (arg == NULL && i + 1 < argc) {
                        arg = argv[i + 1];
                        next_used = 1;
                    }
                    if (option(c, arg, from_env) && next_used)
                        i++;
                    if (c != 'j' && c != 'l')
                        break;
                    if (a[j + 1] >= '0' && a[j + 1] <= '9')
                        break;
                    continue;
                }
                option(c, NULL, from_env);
            }
        } else if (looks_like_assignment(a)) {
            words_add(&cmdvars, a);
        } else if (!from_env) {
            words_add(&goals, a);
        }
    }
}

/* MAKEFLAGS: "ks -I dir -- VAR=value", backslash escapes spaces */
static void parse_makeflags(const char *mf)
{
    struct words ws = {0};
    struct buf w;
    const char *p = mf;

    buf_init(&w);
    while (*p) {
        while (is_ws((unsigned char) *p))
            p++;
        if (*p == '\0')
            break;
        while (*p && !is_ws((unsigned char) *p)) {
            if (*p == '\\' && p[1])
                p++;
            buf_addc(&w, *p++);
        }
        words_add(&ws, w.s);
        buf_free(&w);
    }
    if (ws.n > 0 && ws.w[0][0] != '-' && !looks_like_assignment(ws.w[0])) {
        char *t = xmalloc(strlen(ws.w[0]) + 2);

        sprintf(t, "-%s", ws.w[0]);
        free(ws.w[0]);
        ws.w[0] = t;
    }
    parse_args(ws.n, ws.w, 1);
    words_free(&ws);
}

/* Name length of a command line assignment ("VAR", "VAR+", "VAR:" ...) */
static size_t cmdvar_name_len(const char *a)
{
    size_t n = strcspn(a, "=");

    while (n > 0 && strchr(":+?!", a[n - 1]))
        n--;
    while (n > 0 && is_ws((unsigned char) a[n - 1]))
        n--;
    return n;
}

/* A plain assignment to the same name later on the command line replaces cmdvars.w[i] */
static int cmdvar_overridden(int i)
{
    size_t n = cmdvar_name_len(cmdvars.w[i]);

    for (int j = i + 1; j < cmdvars.n; j++) {
        const char *b = cmdvars.w[j];

        if (cmdvar_name_len(b) == n && strncmp(b, cmdvars.w[i], n) == 0 && (b[n] == '=' || b[n] == ':'))
            return 1;
    }
    return 0;
}

static void set_makeflags(void)
{
    struct buf b;
    struct var *v;

    buf_init(&b);
    buf_adds(&b, flag_letters);
    if (cmdvars.n > 0) {
        buf_adds(&b, b.len ? " -- " : "-- ");
        int first = 1;

        for (int i = 0; i < cmdvars.n; i++) {
            if (cmdvar_overridden(i))
                continue;
            if (!first)
                buf_addc(&b, ' ');
            first = 0;
            for (const char *p = cmdvars.w[i]; *p; p++) {
                if (is_ws((unsigned char) *p) || *p == '\\')
                    buf_addc(&b, '\\');
                buf_addc(&b, *p);
            }
        }
    }
    v = var_set("MAKEFLAGS", b.s ? b.s : "", O_FILE, F_SIMPLE);
    v->exported = 1;
    buf_free(&b);
    buf_init(&b);
    if (flag_letters[0]) {
        buf_addc(&b, '-');
        buf_adds(&b, flag_letters);
    }
    var_set("MFLAGS", b.s ? b.s : "", O_FILE, F_SIMPLE);
    buf_free(&b);
}

static void apply_cmdvars(void)
{
    for (int i = 0; i < cmdvars.n; i++) {
        const char *a = cmdvars.w[i], *eq = strchr(a, '=');
        size_t n = (size_t) (eq - a);
        int op = '=';
        char *name;

        if (n > 0 && strchr(":+?!", a[n - 1]) != NULL) {
            op = a[n - 1];
            n--;
            while (n > 0 && a[n - 1] == ':')
                n--;
        }
        name = xstrndup(a, n);
        var_assign(name, op, eq + 1, O_CMDLINE);
        free(name);
    }
}

/* $(MAKE): an absolute path, so recursion works after -C */
static char *make_path(const char *argv0)
{
    char cwd[PATH_MAX];

    if (strchr(argv0, '/') != NULL) {
        char *p;

        if (argv0[0] == '/' || getcwd(cwd, sizeof(cwd)) == NULL)
            return xstrdup(argv0);
        p = xmalloc(strlen(cwd) + strlen(argv0) + 2);
        sprintf(p, "%s/%s", cwd, argv0);
        return p;
    } else {
        const char *path = getenv("PATH");
        char *copy, *dir, *save = NULL;

        if (path == NULL)
            return xstrdup(argv0);
        copy = xstrdup(path);
        for (dir = strtok_r(copy, ":", &save); dir != NULL; dir = strtok_r(NULL, ":", &save)) {
            char *p = xmalloc(strlen(dir) + strlen(argv0) + 2);

            sprintf(p, "%s/%s", dir, argv0);
            if (access(p, X_OK) == 0) {
                free(copy);
                return p;
            }
            free(p);
        }
        free(copy);
        return xstrdup(argv0);
    }
}

static void print_dir(const char *what)
{
    char cwd[PATH_MAX];

    if (getcwd(cwd, sizeof(cwd)) == NULL)
        return;
    if (makelevel > 0)
        printf("%s[%d]: %s directory '%s'\n", progname, makelevel, what, cwd);
    else
        printf("%s: %s directory '%s'\n", progname, what, cwd);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *mf = getenv("MAKEFLAGS"), *lvl = getenv("MAKELEVEL");
    char *make;
    char cwd[PATH_MAX];
    int status = 0;
    int show_dirs;

    if (lvl != NULL)
        makelevel = atoi(lvl);
    make = make_path(argv[0]);
    if (mf != NULL)
        parse_makeflags(mf);
    parse_args(argc - 1, argv + 1, 0);

    builtin_vars();
    var_import_env(environ);
    var_set("MAKE", make, O_DEFAULT, F_RECURSIVE);
    var_set("MAKE_VERSION", MAKE_VERSION, O_DEFAULT, F_SIMPLE);
    var_set("MAKE_COMMAND", make, O_DEFAULT, F_SIMPLE);
    var_set(".FEATURES", "target-specific order-only second-expansion else-if oneshell", O_DEFAULT, F_SIMPLE);
    free(make);
    apply_cmdvars();
    if (!no_builtin)
        builtin_rules();
    for (int i = 0; i < oldfiles.n; i++)
        file_get(oldfiles.w[i])->oldfile = 1;

    for (int i = 0; i < dirs.n; i++)
        if (chdir(dirs.w[i]) < 0) {
            fprintf(stderr, "%s: *** %s: %s.  Stop.\n", progname, dirs.w[i], strerror(errno));
            exit(2);
        }
    show_dirs = !no_print_dir && !silent_mode && (print_dirs || dirs.n > 0);
    if (getcwd(cwd, sizeof(cwd)) != NULL)
        var_set("CURDIR", cwd, O_FILE, F_SIMPLE);
    {
        char l[16];

        snprintf(l, sizeof(l), "%d", makelevel);
        var_set("MAKELEVEL", l, O_FILE, F_SIMPLE);
    }
    {
        struct buf b;

        buf_init(&b);
        for (int i = 0; i < goals.n; i++)
            buf_addword(&b, goals.w[i], strlen(goals.w[i]));
        var_set("MAKECMDGOALS", b.s ? b.s : "", O_FILE, F_SIMPLE);
        buf_free(&b);
    }
    set_makeflags();
    var_set("MAKEFILE_LIST", "", O_FILE, F_SIMPLE);
    install_signals();
    if (show_dirs)
        print_dir("Entering");

    if (makefiles.n > 0) {
        for (int i = 0; i < makefiles.n; i++)
            if (read_makefile(makefiles.w[i], 1) < 0) {
                fprintf(stderr, "%s: *** No rule to make target '%s'.  Stop.\n", progname, makefiles.w[i]);
                exit(2);
            }
    } else {
        static const char *const defaults[] = {"GNUmakefile", "makefile", "Makefile", NULL};
        struct stat st;
        int found = 0;

        for (int i = 0; defaults[i] && !found; i++)
            if (stat(defaults[i], &st) == 0) {
                read_makefile(defaults[i], 1);
                found = 1;
            }
        if (!found && goals.n == 0) {
            fprintf(stderr, "%s: *** No targets specified and no makefile found.  Stop.\n", progname);
            exit(2);
        }
    }
    if (print_db)
        print_database();

    if (goals.n == 0) {
        char *dg = var_value(".DEFAULT_GOAL");
        char *t = trim(dg);

        if (*t)
            words_add(&goals, t);
        else if (default_goal != NULL)
            words_add(&goals, default_goal);
        free(dg);
        free(t);
        if (goals.n == 0) {
            if (print_db)
                exit(0);
            fprintf(stderr, "%s: *** No targets.  Stop.\n", progname);
            exit(2);
        }
    }
    for (int i = 0; i < goals.n; i++) {
        if (build_goal(file_get(goals.w[i]))) {
            status = 2;
            if (!keep_going)
                break;
        }
    }
    if (show_dirs)
        print_dir("Leaving");
    fflush(stdout);
    if (status)
        return status;
    return question_failed ? 1 : 0;
}
