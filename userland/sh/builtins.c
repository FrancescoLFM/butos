/* Builtin commands (test/[ in bltin_test.c, printf and echo in bltin_printf.c) */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <ctype.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/times.h>

/* ------------------------------------------------------------------ helpers */

static int parse_int(const char *s, int *out)
{
    char *end;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || errno != 0 || v > INT_MAX || v < INT_MIN)
        return -1;
    *out = (int) v;
    return 0;
}

static int usage(const char *name, const char *text)
{
    sh_warn("usage: %s %s", name, text);
    return 2;
}

/* ------------------------------------------------------------------ simple ones */

static int b_true(int argc, char **argv)
{
    (void) argc;
    (void) argv;
    return 0;
}

static int b_false(int argc, char **argv)
{
    (void) argc;
    (void) argv;
    return 1;
}

static int b_exit(int argc, char **argv)
{
    static int warned;
    int n = laststatus;

    if (argc > 1 && parse_int(argv[1], &n) < 0) {
        sh_warn("exit: %s: numeric argument required", argv[1]);
        n = 2;
    }
    if (opt.interactive && !in_subshell && jobs_any_stopped() && !warned) {
        warned = 1;
        sh_warn("there are stopped jobs");
        return 1;
    }
    sh_exit(n & 255);
}

static int b_return(int argc, char **argv)
{
    int n = laststatus;

    if (argc > 1 && parse_int(argv[1], &n) < 0) {
        sh_warn("return: %s: numeric argument required", argv[1]);
        n = 2;
    }
    evalskip = SKIP_RETURN;
    skipcount = 0;
    return n & 255;
}

static int b_breakcont(int argc, char **argv)
{
    int n = 1;

    if (argc > 1 && (parse_int(argv[1], &n) < 0 || n < 1)) {
        sh_warn("%s: %s: bad number", argv[0], argv[1]);
        return 1;
    }
    if (loopnest == 0)
        return 0;
    if (n > loopnest)
        n = loopnest;
    evalskip = argv[0][0] == 'b' ? SKIP_BREAK : SKIP_CONTINUE;
    skipcount = n;
    return 0;
}

static int b_shift(int argc, char **argv)
{
    int n = 1;

    if (argc > 1 && (parse_int(argv[1], &n) < 0 || n < 0)) {
        sh_warn("shift: %s: bad number", argv[1]);
        return 1;
    }
    if (n > posparams.argc) {
        sh_warn("shift: can't shift that many");
        return 1;
    }
    for (int i = 0; i < n; i++)
        free(posparams.argv[i]);
    memmove(posparams.argv, posparams.argv + n, sizeof(char *) * (size_t) (posparams.argc - n + 1));
    posparams.argc -= n;
    return 0;
}

static int b_eval(int argc, char **argv)
{
    struct str s;
    int st;

    if (argc < 2)
        return 0;
    str_init(&s);
    for (int i = 1; i < argc; i++) {
        if (i > 1)
            str_addc(&s, ' ');
        str_adds(&s, argv[i]);
    }
    str_cstr(&s);
    st = eval_string(s.s, 0);
    str_free(&s);
    return st;
}

static char *find_dot_file(const char *name)
{
    int err;
    char *p;

    if (strchr(name, '/') != NULL)
        return xstrdup(name);
    {
        /* PATH search for a readable file, then the current directory */
        const char *path = getvar("PATH");
        struct str s;

        str_init(&s);
        while (path != NULL) {
            const char *colon = strchr(path, ':');
            size_t n = colon ? (size_t) (colon - path) : strlen(path);
            struct stat st;

            s.len = 0;
            str_addn(&s, n ? path : ".", n ? n : 1);
            str_addc(&s, '/');
            str_adds(&s, name);
            str_cstr(&s);
            if (stat(s.s, &st) == 0 && S_ISREG(st.st_mode))
                return str_release(&s);
            path = colon ? colon + 1 : NULL;
        }
        str_free(&s);
    }
    (void) err;
    p = NULL;
    if (access(name, R_OK) == 0)
        p = xstrdup(name);
    return p;
}

static int b_dot(int argc, char **argv)
{
    char *path;
    int st;
    struct params saved = { 0, NULL };

    if (argc < 2)
        return usage(".", "file [args]");
    path = find_dot_file(argv[1]);
    if (path == NULL) {
        sh_warn(".: %s: not found", argv[1]);
        if (!opt.interactive)
            sh_exit(1);
        return 1;
    }
    if (argc > 2) {
        saved = posparams;
        posparams.argc = 0;
        posparams.argv = NULL;
        params_set(argv + 2, argc - 2);
    }
    st = source_file(path, 1);
    if (st < 0)
        st = 1;
    if (argc > 2) {
        params_free(&posparams);
        posparams = saved;
    }
    free(path);
    return st;
}

static int b_exec(int argc, char **argv)
{
    char *path = NULL;
    int err = ENOENT;

    if (argc < 2)
        return 0;
    if (strchr(argv[1], '/') == NULL) {
        path = find_in_path(argv[1], getvar("PATH"), &err);
        if (path == NULL) {
            sh_warn("%s: %s", argv[1], err == EACCES ? "permission denied" : "not found");
            if (opt.interactive)
                return err == EACCES ? 126 : 127;
            sh_exit(err == EACCES ? 126 : 127);
        }
        free(path);
    }
    if (ttyfd >= 0) {
        fd_unregister(&ttyfd);
        close(ttyfd);
        ttyfd = -1;
    }
    signals_child_default(0);
    shell_exec(argv + 1, build_env());
}

/* ------------------------------------------------------------------ variables */

static int b_export(int argc, char **argv)
{
    int ro = argv[0][0] == 'r', st = 0, i = 1;

    if (argc > 1 && strcmp(argv[1], "-p") == 0)
        i++;
    if (i >= argc) {
        vars_list(ro ? 2 : 1);
        return 0;
    }
    for (; i < argc; i++) {
        const char *eq = strchr(argv[i], '=');
        char *name = eq ? xstrndup(argv[i], (size_t) (eq - argv[i])) : xstrdup(argv[i]);

        if (!is_name(name)) {
            sh_warn("%s: %s: bad variable name", argv[0], name);
            st = 1;
        } else if (eq != NULL) {
            if (setvar(name, eq + 1, ro ? 0 : V_EXPORT) < 0) {
                sh_warn("%s: is read only", name);
                st = 1;
            }
            if (ro)
                var_setflags(name, V_READONLY);
        } else {
            var_setflags(name, ro ? V_READONLY : V_EXPORT);
        }
        free(name);
    }
    return st;
}

static int b_unset(int argc, char **argv)
{
    int mode = 0, st = 0, i = 1;

    for (; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-f") == 0)
            mode = 'f';
        else if (strcmp(argv[i], "-v") == 0)
            mode = 'v';
        else if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else
            return usage("unset", "[-fv] name...");
    }
    for (; i < argc; i++) {
        if (mode == 'f') {
            func_unset(argv[i]);
        } else if (mode == 'v' || var_flags(argv[i]) >= 0 || func_lookup(argv[i]) == NULL) {
            if (unsetvar(argv[i]) < 0) {
                sh_warn("unset: %s: is read only", argv[i]);
                st = 1;
            }
        } else {
            func_unset(argv[i]);
        }
    }
    return st;
}

static int b_local(int argc, char **argv)
{
    int st = 0;

    if (funcnest == 0) {
        sh_warn("local: not in a function");
        return 1;
    }
    for (int i = 1; i < argc; i++) {
        const char *eq = strchr(argv[i], '=');
        char *name = eq ? xstrndup(argv[i], (size_t) (eq - argv[i])) : xstrdup(argv[i]);

        if (!is_name(name)) {
            sh_warn("local: %s: bad variable name", name);
            st = 1;
        } else {
            scope_local(name);
            if (eq != NULL && setvar(name, eq + 1, 0) < 0) {
                sh_warn("%s: is read only", name);
                st = 1;
            }
        }
        free(name);
    }
    return st;
}

static int b_set(int argc, char **argv)
{
    int i = 1, set_params = 0;

    if (argc == 1) {
        vars_list(0);
        return 0;
    }
    for (; i < argc; i++) {
        char *a = argv[i];
        int on;

        if (a[0] != '-' && a[0] != '+')
            break;
        if (strcmp(a, "--") == 0) {
            i++;
            set_params = 1;
            break;
        }
        if (strcmp(a, "-") == 0) {
            opt.xtrace = opt.verbose = 0;
            i++;
            break;
        }
        on = a[0] == '-';
        for (int k = 1; a[k]; k++) {
            if (a[k] == 'o') {
                if (i + 1 >= argc || argv[i + 1][0] == '-' || argv[i + 1][0] == '+') {
                    print_options(!on);
                    continue;
                }
                if (set_option_name(argv[++i], on) < 0) {
                    sh_warn("set: %s: bad option", argv[i]);
                    return 2;
                }
            } else if (set_option_letter(a[k], on) < 0) {
                sh_warn("set: -%c: bad option", a[k]);
                return 2;
            }
        }
    }
    if (i < argc || set_params)
        params_set(argv + i, argc - i);
    return 0;
}

/* ------------------------------------------------------------------ cd / pwd */

/* Logical path of dir relative to the current $PWD, with . and .. resolved */
static char *logical_path(const char *dir)
{
    const char *pwd = getvar("PWD");
    struct str in, out;
    char *p, *tok, *save = NULL;

    str_init(&in);
    if (dir[0] != '/') {
        if (pwd == NULL || pwd[0] != '/')
            return NULL;
        str_adds(&in, pwd);
        str_addc(&in, '/');
    }
    str_adds(&in, dir);
    str_cstr(&in);
    str_init(&out);
    for (p = in.s; (tok = strtok_r(p, "/", &save)) != NULL; p = NULL) {
        if (strcmp(tok, ".") == 0)
            continue;
        if (strcmp(tok, "..") == 0) {
            while (out.len > 0 && out.s[out.len - 1] != '/')
                out.len--;
            if (out.len > 0)
                out.len--;
            continue;
        }
        str_addc(&out, '/');
        str_adds(&out, tok);
    }
    if (out.len == 0)
        str_addc(&out, '/');
    str_free(&in);
    str_cstr(&out);
    return str_release(&out);
}

static void update_pwd(const char *oldpwd, const char *target)
{
    char buf[PATH_MAX];
    char *lp = target != NULL ? logical_path(target) : NULL;
    struct stat a, b;

    if (oldpwd != NULL)
        setvar("OLDPWD", oldpwd, V_EXPORT);
    if (lp != NULL && stat(lp, &a) == 0 && stat(".", &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev)
        setvar("PWD", lp, V_EXPORT);
    else if (getcwd(buf, sizeof(buf)) != NULL)
        setvar("PWD", buf, V_EXPORT);
    free(lp);
}

static int b_cd(int argc, char **argv)
{
    const char *dir;
    char *old = NULL, *target = NULL;
    int i = 1, print = 0;

    while (i < argc && (strcmp(argv[i], "-L") == 0 || strcmp(argv[i], "-P") == 0))
        i++;
    if (i < argc && strcmp(argv[i], "--") == 0)
        i++;
    if (i >= argc) {
        dir = getvar("HOME");
        if (dir == NULL || *dir == '\0') {
            sh_warn("cd: HOME not set");
            return 1;
        }
    } else if (strcmp(argv[i], "-") == 0) {
        dir = getvar("OLDPWD");
        if (dir == NULL) {
            sh_warn("cd: OLDPWD not set");
            return 1;
        }
        print = 1;
    } else {
        dir = argv[i];
    }
    if (getvar("PWD") != NULL)
        old = xstrdup(getvar("PWD"));
    /* CDPATH for relative names not starting with . or .. */
    if (dir[0] != '/' && dir[0] != '.' && getvar("CDPATH") != NULL) {
        const char *cp = getvar("CDPATH");
        struct str s;

        str_init(&s);
        while (cp != NULL) {
            const char *colon = strchr(cp, ':');
            size_t n = colon ? (size_t) (colon - cp) : strlen(cp);
            struct stat st;

            s.len = 0;
            if (n > 0) {
                str_addn(&s, cp, n);
                str_addc(&s, '/');
            }
            str_adds(&s, dir);
            str_cstr(&s);
            if (stat(s.s, &st) == 0 && S_ISDIR(st.st_mode)) {
                target = str_release(&s);
                print = n > 0;
                break;
            }
            cp = colon ? colon + 1 : NULL;
        }
        str_free(&s);
    }
    if (target == NULL)
        target = xstrdup(dir);
    {
        /* -L (default): change to the logical path, so "cd .." undoes "cd link" */
        char *lp = logical_path(target);

        if (lp != NULL && chdir(lp) == 0) {
            free(target);
            target = lp;
            lp = NULL;
        }
        free(lp);
    }
    if (strcmp(target, getvar("PWD") ? getvar("PWD") : "") != 0 && chdir(target) < 0) {
        sh_warn("cd: %s: %s", dir, strerror(errno));
        free(target);
        free(old);
        return 1;
    }
    update_pwd(old, target);
    free(target);
    if (print)
        outfmt(&out1, "%s\n", getvar("PWD") ? getvar("PWD") : "");
    free(old);
    return 0;
}

static int b_pwd(int argc, char **argv)
{
    char buf[PATH_MAX];
    const char *pwd = getvar("PWD");
    struct stat a, b;

    if (!(argc > 1 && strcmp(argv[1], "-P") == 0) && pwd != NULL && pwd[0] == '/' && stat(pwd, &a) == 0 &&
        stat(".", &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev) {
        outfmt(&out1, "%s\n", pwd);
        return 0;
    }
    if (getcwd(buf, sizeof(buf)) == NULL) {
        sh_warn("pwd: %s", strerror(errno));
        return 1;
    }
    outfmt(&out1, "%s\n", buf);
    return 0;
}

/* ------------------------------------------------------------------ read */

static int b_read(int argc, char **argv)
{
    int raw = 0, i = 1, eof = 0, nchars = -1, silent = 0;
    const char *prompt = NULL;
    char delim = '\n';
    struct str line;
    struct str esc;     /* 1 for characters that were escaped (not delimiters) */
    const char *ifs;
    int nvars;
    char **vars;
    static char *reply[] = { "REPLY", NULL };
    size_t pos = 0;

    for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k]; k++) {
            char c = argv[i][k];

            if (c == 'r') {
                raw = 1;
            } else if (c == 's') {
                silent = 1;
            } else if (c == 'p' || c == 'd' || c == 'n') {
                const char *val = argv[i][k + 1] ? argv[i] + k + 1 : (i + 1 < argc ? argv[++i] : NULL);

                if (val == NULL)
                    return usage("read", "[-rs] [-p prompt] [-d delim] [-n count] [name...]");
                if (c == 'p')
                    prompt = val;
                else if (c == 'd')
                    delim = val[0];
                else
                    nchars = atoi(val);
                break;
            } else {
                return usage("read", "[-rs] [-p prompt] [-d delim] [-n count] [name...]");
            }
        }
    }
    (void) silent;
    if (prompt != NULL && isatty(0)) {
        outs(&out2, prompt);
        outflush(&out2);
    }
    vars = i < argc ? argv + i : reply;
    nvars = i < argc ? argc - i : 1;
    for (int k = 0; k < nvars; k++) {
        if (!is_name(vars[k])) {
            sh_warn("read: %s: bad variable name", vars[k]);
            return 2;
        }
    }

    str_init(&line);
    str_init(&esc);
    for (;;) {
        char c;
        ssize_t n;

        if (nchars >= 0 && (int) line.len >= nchars)
            break;
        n = read(0, &c, 1);
        if (n < 0 && errno == EINTR) {
            if (pending_signals) {
                str_free(&line);
                str_free(&esc);
                return 128 + SIGINT;
            }
            continue;
        }
        if (n <= 0) {
            eof = 1;
            break;
        }
        if (c == delim)
            break;
        if (c == '\\' && !raw) {
            n = read(0, &c, 1);
            if (n <= 0) {
                eof = 1;
                break;
            }
            if (c == '\n')
                continue;
            str_addc(&line, c);
            str_addc(&esc, 1);
            continue;
        }
        str_addc(&line, c);
        str_addc(&esc, 0);
    }
    str_cstr(&line);
    str_cstr(&esc);

    ifs = getvar("IFS");
    if (ifs == NULL)
        ifs = " \t\n";
#define IS_IFS(k)   (!esc.s[k] && line.s[k] != '\0' && strchr(ifs, line.s[k]) != NULL)
#define IS_IFSWS(k) (IS_IFS(k) && (line.s[k] == ' ' || line.s[k] == '\t' || line.s[k] == '\n'))
    while (pos < line.len && IS_IFSWS(pos))
        pos++;
    for (int k = 0; k < nvars; k++) {
        struct str val;

        str_init(&val);
        if (k == nvars - 1) {
            size_t end = line.len;

            while (end > pos && IS_IFSWS(end - 1))
                end--;
            str_addn(&val, line.s + pos, end - pos);
            pos = line.len;
        } else {
            while (pos < line.len && !IS_IFS(pos))
                str_addc(&val, line.s[pos++]);
            /* the delimiter: IFS whitespace, at most one other IFS char, whitespace */
            while (pos < line.len && IS_IFSWS(pos))
                pos++;
            if (pos < line.len && IS_IFS(pos))
                pos++;
            while (pos < line.len && IS_IFSWS(pos))
                pos++;
        }
        str_cstr(&val);
        if (setvar(vars[k], val.s, 0) < 0) {
            sh_warn("read: %s: is read only", vars[k]);
            str_free(&val);
            str_free(&line);
            str_free(&esc);
            return 2;
        }
        str_free(&val);
    }
#undef IS_IFS
#undef IS_IFSWS
    str_free(&line);
    str_free(&esc);
    return eof ? 1 : 0;
}

/* ------------------------------------------------------------------ getopts */

static int getopts_pos;
static int in_getopts;

void getopts_reset(void)
{
    if (!in_getopts)
        getopts_pos = 0;
}

static int b_getopts(int argc, char **argv)
{
    const char *optstr, *name, *arg, *o;
    char **args;
    int nargs, optind = 1, silent;
    char c, buf[2] = { 0, 0 };
    const char *v;

    if (argc < 3)
        return usage("getopts", "optstring name [args]");
    optstr = argv[1];
    name = argv[2];
    silent = optstr[0] == ':';
    if (argc > 3) {
        args = argv + 3;
        nargs = argc - 3;
    } else {
        args = posparams.argv;
        nargs = posparams.argc;
    }
    v = getvar("OPTIND");
    if (v != NULL)
        optind = atoi(v);
    if (optind < 1)
        optind = 1;
    in_getopts = 1;
    if (getopts_pos == 0) {
        if (optind > nargs || args[optind - 1][0] != '-' || args[optind - 1][1] == '\0')
            goto done;
        if (strcmp(args[optind - 1], "--") == 0) {
            optind++;
            goto done;
        }
        getopts_pos = 1;
    }
    arg = args[optind - 1];
    c = arg[getopts_pos++];
    o = c != ':' ? strchr(optstr + silent, c) : NULL;
    if (o == NULL) {
        buf[0] = c;
        if (silent) {
            setvar("OPTARG", buf, 0);
        } else {
            sh_warn("illegal option -- %c", c);
            unsetvar("OPTARG");
        }
        setvar(name, "?", 0);
    } else if (o[1] == ':') {
        if (arg[getopts_pos] != '\0') {
            setvar("OPTARG", arg + getopts_pos, 0);
            optind++;
            getopts_pos = 0;
        } else if (optind < nargs) {
            setvar("OPTARG", args[optind], 0);
            optind += 2;
            getopts_pos = 0;
        } else {
            buf[0] = c;
            if (silent) {
                setvar("OPTARG", buf, 0);
                setvar(name, ":", 0);
            } else {
                sh_warn("option requires an argument -- %c", c);
                unsetvar("OPTARG");
                setvar(name, "?", 0);
            }
            optind++;
            getopts_pos = 0;
            setvar_int("OPTIND", optind);
            in_getopts = 0;
            return 0;
        }
        buf[0] = c;
        setvar(name, buf, 0);
    } else {
        buf[0] = c;
        setvar(name, buf, 0);
        unsetvar("OPTARG");
    }
    if (getopts_pos > 0 && arg[getopts_pos] == '\0') {
        optind++;
        getopts_pos = 0;
    }
    setvar_int("OPTIND", optind);
    in_getopts = 0;
    return 0;
done:
    getopts_pos = 0;
    setvar_int("OPTIND", optind);
    setvar(name, "?", 0);
    in_getopts = 0;
    return 1;
}

/* ------------------------------------------------------------------ alias, type, command, hash */

static int b_alias(int argc, char **argv)
{
    int st = 0;

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "-p") == 0)) {
        alias_list();
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        const char *eq = strchr(argv[i], '=');

        if (eq != NULL && eq != argv[i]) {
            char *name = xstrndup(argv[i], (size_t) (eq - argv[i]));

            alias_set(name, eq + 1);
            free(name);
        } else {
            struct alias *a = alias_lookup(argv[i]);

            if (a == NULL) {
                sh_warn("alias: %s: not found", argv[i]);
                st = 1;
            } else {
                alias_print(a);
            }
        }
    }
    return st;
}

static int b_unalias(int argc, char **argv)
{
    int st = 0;

    if (argc > 1 && strcmp(argv[1], "-a") == 0) {
        alias_unset_all();
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        if (alias_unset(argv[i]) < 0) {
            sh_warn("unalias: %s: not found", argv[i]);
            st = 1;
        }
    }
    return st;
}

/* mode 'v': command -v, 'V': command -V / type */
static int describe(const char *name, int mode)
{
    struct alias *a;
    char *path;
    int t;

    if (is_keyword(name)) {
        if (mode == 'v')
            outfmt(&out1, "%s\n", name);
        else
            outfmt(&out1, "%s is a shell keyword\n", name);
        return 0;
    }
    if ((a = alias_lookup(name)) != NULL) {
        if (mode == 'v') {
            alias_print(a);
        } else {
            outfmt(&out1, "%s is an alias for ", name);
            outs(&out1, a->value);
            outc(&out1, '\n');
        }
        return 0;
    }
    t = command_type(name, &path, 0);
    switch (t) {
    case CMD_SPECIAL:
    case CMD_BUILTIN:
    case CMD_FUNCTION:
        if (mode == 'v')
            outfmt(&out1, "%s\n", name);
        else
            outfmt(&out1, "%s is a %s\n", name,
                   t == CMD_FUNCTION ? "shell function" : t == CMD_SPECIAL ? "special shell builtin" : "shell builtin");
        return 0;
    case CMD_EXTERNAL:
        if (mode == 'v')
            outfmt(&out1, "%s\n", path);
        else
            outfmt(&out1, "%s is %s\n", name, path);
        free(path);
        return 0;
    }
    if (mode != 'v')
        sh_warn("%s: not found", name);
    return 1;
}

static int b_type(int argc, char **argv)
{
    int st = 0;

    for (int i = 1; i < argc; i++)
        if (describe(argv[i], 'V') != 0)
            st = 1;
    return st;
}

static int b_command(int argc, char **argv)
{
    int i = 1, mode = 0, usepath = 0;

    for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        }
        for (int k = 1; argv[i][k]; k++) {
            if (argv[i][k] == 'v' || argv[i][k] == 'V')
                mode = argv[i][k];
            else if (argv[i][k] == 'p')
                usepath = 1;
            else
                return usage("command", "[-pvV] command [arg...]");
        }
    }
    if (i >= argc)
        return 0;
    if (mode) {
        int st = 0;

        for (; i < argc; i++)
            if (describe(argv[i], mode) != 0)
                st = 1;
        return st;
    }
    {
        const struct builtin *b = builtin_lookup(argv[i]);
        struct job *j;
        struct str cmd;

        if (b != NULL)
            return run_builtin(b, argc - i, argv + i);
        if (usepath && strchr(argv[i], '/') == NULL) {
            int err;
            char *p = find_in_path(argv[i], "/bin:/usr/bin:/sbin:/usr/sbin", &err);

            if (p == NULL) {
                sh_warn("%s: not found", argv[i]);
                return 127;
            }
            argv[i] = p;    /* leaked: argv belongs to the caller */
        }
        j = job_new();
        str_init(&cmd);
        for (int k = i; k < argc; k++) {
            if (k > i)
                str_addc(&cmd, ' ');
            str_adds(&cmd, argv[k]);
        }
        str_cstr(&cmd);
        j->cmd = str_release(&cmd);
        if (job_fork(j, 1) == 0)
            shell_exec(argv + i, build_env());
        return job_wait(j);
    }
}

static int b_hash(int argc, char **argv)
{
    int st = 0;

    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-')
            continue;
        if (command_type(argv[i], NULL, 0) == CMD_NOTFOUND) {
            sh_warn("hash: %s: not found", argv[i]);
            st = 1;
        }
    }
    return st;
}

/* ------------------------------------------------------------------ jobs */

static int b_jobs(int argc, char **argv)
{
    int mode = 0, i = 1;

    for (; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-l") == 0)
            mode = 1;
        else if (strcmp(argv[i], "-p") == 0)
            mode = 2;
        else
            return usage("jobs", "[-lp] [job...]");
    }
    jobs_list(mode, argc - i, argv + i);
    return 0;
}

static int b_fg(int argc, char **argv)
{
    struct job *j;

    if (!jobctl) {
        sh_warn("%s: no job control", argv[0]);
        return 1;
    }
    if (argv[0][0] == 'f') {
        j = job_find(argc > 1 ? argv[1] : NULL, 0);
        return j != NULL ? job_fg(j) : 1;
    }
    if (argc == 1) {
        j = job_find(NULL, 0);
        return j != NULL ? job_bg(j) : 1;
    }
    for (int i = 1; i < argc; i++) {
        j = job_find(argv[i], 0);
        if (j == NULL)
            return 1;
        job_bg(j);
    }
    return 0;
}

static int b_wait(int argc, char **argv)
{
    int st = 0;

    if (argc == 1)
        return wait_for_pid(0, 1);
    for (int i = 1; i < argc; i++) {
        pid_t pid;

        if (argv[i][0] == '%') {
            struct job *j = job_find(argv[i], 0);

            if (j == NULL) {
                st = 127;
                continue;
            }
            pid = j->procs[j->nprocs - 1].pid;
        } else {
            int n;

            if (parse_int(argv[i], &n) < 0 || n <= 0) {
                sh_warn("wait: %s: bad pid", argv[i]);
                st = 2;
                continue;
            }
            pid = n;
        }
        st = wait_for_pid(pid, 1);
    }
    return st;
}

static void list_signals(void)
{
    for (int s = 1; s < NSIGS; s++) {
        const char *n = sig_name(s);

        if (n != NULL)
            outfmt(&out1, "%2d) SIG%-8s%s", s, n, s % 4 == 0 ? "\n" : "");
    }
    outc(&out1, '\n');
}

static int b_kill(int argc, char **argv)
{
    int sig = SIGTERM, i = 1, st = 0;

    if (argc < 2)
        return usage("kill", "[-s signal | -signal] pid|%job... | -l [status]");
    if (strcmp(argv[1], "-l") == 0 || strcmp(argv[1], "-L") == 0) {
        if (argc == 2) {
            list_signals();
            return 0;
        }
        for (i = 2; i < argc; i++) {
            int n = atoi(argv[i]);
            const char *name;

            if (n > 128)
                n -= 128;
            name = isdigit((unsigned char) argv[i][0]) ? sig_name(n) : NULL;
            if (name != NULL) {
                outfmt(&out1, "%s\n", name);
            } else {
                int s = sig_number(argv[i]);

                if (s < 0) {
                    sh_warn("kill: %s: bad signal", argv[i]);
                    st = 1;
                } else {
                    outfmt(&out1, "%d\n", s);
                }
            }
        }
        return st;
    }
    if (strcmp(argv[1], "-s") == 0 || strcmp(argv[1], "-n") == 0) {
        if (argc < 3)
            return usage("kill", "-s signal pid...");
        sig = sig_number(argv[2]);
        i = 3;
    } else if (argv[1][0] == '-' && strcmp(argv[1], "--") != 0) {
        sig = sig_number(argv[1] + 1);
        i = 2;
    } else if (strcmp(argv[1], "--") == 0) {
        i = 2;
    }
    if (sig < 0) {
        sh_warn("kill: bad signal");
        return 2;
    }
    if (i < argc && strcmp(argv[i], "--") == 0)
        i++;
    for (; i < argc; i++) {
        if (argv[i][0] == '%') {
            struct job *j = job_find(argv[i], 0);

            if (j == NULL) {
                st = 1;
                continue;
            }
            if (jobctl) {
                if (kill(-j->pgid, sig) < 0) {
                    sh_warn("kill: %s: %s", argv[i], strerror(errno));
                    st = 1;
                }
            } else {
                for (int k = 0; k < j->nprocs; k++)
                    kill(j->procs[k].pid, sig);
            }
            if (sig == SIGCONT && j->state == PS_STOPPED)
                job_bg(j);
        } else {
            int pid;

            if (parse_int(argv[i], &pid) < 0) {
                sh_warn("kill: %s: arguments must be process or job IDs", argv[i]);
                st = 1;
                continue;
            }
            if (kill(pid, sig) < 0) {
                sh_warn("kill: %d: %s", pid, strerror(errno));
                st = 1;
            }
        }
    }
    return st;
}

/* ------------------------------------------------------------------ trap */

static int b_trap(int argc, char **argv)
{
    int i = 1, st = 0;
    const char *action;

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "-p") == 0)) {
        traps_list();
        return 0;
    }
    if (strcmp(argv[1], "-l") == 0) {
        list_signals();
        return 0;
    }
    if (strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc)
        return 0;
    /* "trap n..." with an unsigned number first: reset all */
    if (isdigit((unsigned char) argv[i][0]) && sig_number(argv[i]) >= 0) {
        action = NULL;
    } else {
        action = argv[i++];
        if (strcmp(action, "-") == 0)
            action = NULL;
    }
    for (; i < argc; i++) {
        int s = sig_number(argv[i]);

        if (s < 0 || trap_set(s, action) < 0) {
            sh_warn("trap: %s: bad trap", argv[i]);
            st = 1;
        }
    }
    return st;
}

/* ------------------------------------------------------------------ umask, times, ulimit */

static int b_umask(int argc, char **argv)
{
    mode_t m = umask(0);
    int i = 1, symbolic = 0;

    umask(m);
    if (i < argc && strcmp(argv[i], "-S") == 0) {
        symbolic = 1;
        i++;
    }
    if (i >= argc) {
        if (symbolic) {
            mode_t p = ~m & 0777;
            const char *who = "ugo";

            for (int k = 0; k < 3; k++) {
                int bits = (p >> (6 - 3 * k)) & 7;

                outfmt(&out1, "%s%c=%s%s%s", k ? "," : "", who[k], bits & 4 ? "r" : "", bits & 2 ? "w" : "",
                       bits & 1 ? "x" : "");
            }
            outc(&out1, '\n');
        } else {
            outfmt(&out1, "%04o\n", (unsigned) m);
        }
        return 0;
    }
    if (isdigit((unsigned char) argv[i][0])) {
        char *end;
        long v = strtol(argv[i], &end, 8);

        if (*end != '\0' || v < 0 || v > 0777) {
            sh_warn("umask: %s: bad mode", argv[i]);
            return 1;
        }
        umask((mode_t) v);
        return 0;
    }
    {
        /* Symbolic: [ugoa]*[=+-][rwx]* clauses separated by commas */
        mode_t perm = ~m & 0777;
        const char *s = argv[i];

        while (*s) {
            mode_t who = 0, bits = 0;
            char op;

            for (; *s && strchr("ugoa", *s); s++)
                who |= *s == 'u' ? 0700 : *s == 'g' ? 0070 : *s == 'o' ? 0007 : 0777;
            if (who == 0)
                who = 0777;
            if (*s != '=' && *s != '+' && *s != '-') {
                sh_warn("umask: %s: bad mode", argv[i]);
                return 1;
            }
            op = *s++;
            for (; *s && strchr("rwx", *s); s++)
                bits |= *s == 'r' ? 0444 : *s == 'w' ? 0222 : 0111;
            bits &= who;
            if (op == '=')
                perm = (perm & ~who) | bits;
            else if (op == '+')
                perm |= bits;
            else
                perm &= ~bits;
            if (*s == ',')
                s++;
            else if (*s) {
                sh_warn("umask: %s: bad mode", argv[i]);
                return 1;
            }
        }
        umask(~perm & 0777);
    }
    return 0;
}

static void print_time(clock_t t, long hz)
{
    long cs = (long) t * 100 / hz;

    outfmt(&out1, "%ldm%ld.%02lds", cs / 6000, (cs / 100) % 60, cs % 100);
}

static int b_times(int argc, char **argv)
{
    struct tms t;
    long hz = sysconf(_SC_CLK_TCK);

    (void) argc;
    (void) argv;
    if (hz <= 0)
        hz = 100;
    times(&t);
    print_time(t.tms_utime, hz);
    outc(&out1, ' ');
    print_time(t.tms_stime, hz);
    outc(&out1, '\n');
    print_time(t.tms_cutime, hz);
    outc(&out1, ' ');
    print_time(t.tms_cstime, hz);
    outc(&out1, '\n');
    return 0;
}

static int b_ulimit(int argc, char **argv)
{
    int i = 1, all = 0;
    char which = 'f';

    for (; i < argc && argv[i][0] == '-'; i++) {
        for (int k = 1; argv[i][k]; k++) {
            if (argv[i][k] == 'a')
                all = 1;
            else if (argv[i][k] != 'H' && argv[i][k] != 'S')
                which = argv[i][k];
        }
    }
    if (all) {
        outs(&out1, "core file size (blocks, -c)   0\n"
                    "data seg size (kbytes, -d)    unlimited\n"
                    "file size (blocks, -f)        unlimited\n"
                    "open files (-n)               64\n"
                    "stack size (kbytes, -s)       8192\n"
                    "cpu time (seconds, -t)        unlimited\n"
                    "virtual memory (kbytes, -v)   unlimited\n");
        return 0;
    }
    if (i < argc)
        return 0;   /* limits can't be changed: accepted and ignored */
    switch (which) {
    case 'n':
        outs(&out1, "64\n");
        break;
    case 's':
        outs(&out1, "8192\n");
        break;
    case 'c':
        outs(&out1, "0\n");
        break;
    default:
        outs(&out1, "unlimited\n");
    }
    return 0;
}

static int b_history(int argc, char **argv)
{
    (void) argc;
    (void) argv;
    history_list();
    return 0;
}

static int b_help(int argc, char **argv)
{
    int col = 0;

    (void) argc;
    (void) argv;
    outs(&out1, "butosh, the butos POSIX shell. Builtin commands:\n");
    for (int i = 0; builtins[i].name != NULL; i++) {
        outfmt(&out1, "%-12s", builtins[i].name);
        if (++col == 6) {
            outc(&out1, '\n');
            col = 0;
        }
    }
    if (col)
        outc(&out1, '\n');
    outs(&out1, "See /usr/share/doc or doc/shell.md for details.\n");
    return 0;
}

/* ------------------------------------------------------------------ table */

const struct builtin builtins[] = {
    { ".", b_dot, 1 },
    { ":", b_true, 1 },
    { "[", bltin_test, 0 },
    { "alias", b_alias, 0 },
    { "bg", b_fg, 0 },
    { "break", b_breakcont, 1 },
    { "cd", b_cd, 0 },
    { "command", b_command, 0 },
    { "continue", b_breakcont, 1 },
    { "echo", bltin_echo, 0 },
    { "eval", b_eval, 1 },
    { "exec", b_exec, 1 },
    { "exit", b_exit, 1 },
    { "export", b_export, 1 },
    { "false", b_false, 0 },
    { "fg", b_fg, 0 },
    { "getopts", b_getopts, 0 },
    { "hash", b_hash, 0 },
    { "help", b_help, 0 },
    { "history", b_history, 0 },
    { "jobs", b_jobs, 0 },
    { "kill", b_kill, 0 },
    { "local", b_local, 0 },
    { "printf", bltin_printf, 0 },
    { "pwd", b_pwd, 0 },
    { "read", b_read, 0 },
    { "readonly", b_export, 1 },
    { "return", b_return, 1 },
    { "set", b_set, 1 },
    { "shift", b_shift, 1 },
    { "test", bltin_test, 0 },
    { "times", b_times, 1 },
    { "trap", b_trap, 1 },
    { "true", b_true, 0 },
    { "type", b_type, 0 },
    { "ulimit", b_ulimit, 0 },
    { "umask", b_umask, 0 },
    { "unalias", b_unalias, 0 },
    { "unset", b_unset, 1 },
    { "wait", b_wait, 0 },
    { NULL, NULL, 0 },
};

const struct builtin *builtin_lookup(const char *name)
{
    for (int i = 0; builtins[i].name != NULL; i++)
        if (strcmp(builtins[i].name, name) == 0)
            return &builtins[i];
    return NULL;
}

int run_builtin(const struct builtin *b, int argc, char **argv)
{
    int st = b->fn(argc, argv);

    if (outflush(&out1) < 0 && st == 0)
        st = 1;
    return st;
}
