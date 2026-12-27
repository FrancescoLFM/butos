/* Shell startup: options, startup files, the read-parse-execute loop */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>

struct shopts opt;
pid_t rootpid;
const char *script_name;
int cur_lineno;
jmp_buf *toplevel;

static const struct {
    char letter;
    const char *name;
    int *ptr;
} options[] = {
    { 'a', "allexport", &opt.allexport },
    { 'b', "notify", &opt.notify },
    { 'C', "noclobber", &opt.noclobber },
    { 'e', "errexit", &opt.errexit },
    { 'f', "noglob", &opt.noglob },
    { 'h', "hashall", &opt.hashall },
    { 'm', "monitor", &opt.monitor },
    { 'n', "noexec", &opt.noexec },
    { 'u', "nounset", &opt.nounset },
    { 'v', "verbose", &opt.verbose },
    { 'x', "xtrace", &opt.xtrace },
    { 0, "ignoreeof", &opt.ignoreeof },
    { 0, "pipefail", &opt.pipefail },
    { 0, "emacs", &opt.emacs },
    { 0, "vi", &opt.vi },
};
#define NOPTIONS ((int) (sizeof(options) / sizeof(options[0])))

static void option_changed(int *ptr)
{
    if (ptr == &opt.monitor && opt.monitor && !jobctl && opt.interactive && !in_subshell)
        jobs_init();
    if (ptr == &opt.monitor && !opt.monitor)
        jobctl = 0;
}

int set_option_letter(int c, int on)
{
    for (int i = 0; i < NOPTIONS; i++) {
        if (options[i].letter == c) {
            *options[i].ptr = on;
            option_changed(options[i].ptr);
            return 0;
        }
    }
    return -1;
}

int set_option_name(const char *name, int on)
{
    for (int i = 0; i < NOPTIONS; i++) {
        if (strcmp(options[i].name, name) == 0) {
            *options[i].ptr = on;
            option_changed(options[i].ptr);
            return 0;
        }
    }
    return -1;
}

void print_options(int reusable)
{
    for (int i = 0; i < NOPTIONS; i++) {
        if (reusable)
            outfmt(&out1, "set %co %s\n", *options[i].ptr ? '-' : '+', options[i].name);
        else
            outfmt(&out1, "%-15s %s\n", options[i].name, *options[i].ptr ? "on" : "off");
    }
}

char *opt_flags_string(void)
{
    char buf[32];
    int n = 0;

    for (int i = 0; i < NOPTIONS; i++)
        if (options[i].letter && *options[i].ptr)
            buf[n++] = options[i].letter;
    if (opt.interactive)
        buf[n++] = 'i';
    if (opt.stdin_cmds)
        buf[n++] = 's';
    buf[n] = '\0';
    return xstrdup(buf);
}

void sh_exit(int status)
{
    if (laststatus != status)
        laststatus = status;
    run_exit_trap();
    if (opt.interactive && !in_subshell)
        history_save();
    flushall();
    exit(status);
}

void sh_abort(int status)
{
    laststatus = status;
    flushall();
    if (opt.interactive && !in_subshell && toplevel != NULL)
        longjmp(*toplevel, 1);
    sh_exit(status);
}

static void set_defaults(void)
{
    char buf[PATH_MAX];
    const char *pwd = getvar("PWD");
    struct stat a, b;

    if (getvar("PATH") == NULL)
        setvar("PATH", "/bin:/usr/bin:/sbin:/usr/sbin", V_EXPORT);
    setvar("IFS", " \t\n", 0);
    if (getvar("PS1") == NULL)
        setvar("PS1", geteuid() == 0 ? "# " : "$ ", 0);
    if (getvar("PS2") == NULL)
        setvar("PS2", "> ", 0);
    if (getvar("PS4") == NULL)
        setvar("PS4", "+ ", 0);
    setvar("OPTIND", "1", 0);
    setvar_int("PPID", (intmax_t) getppid());
    /* PWD: keep the inherited value if it names the current directory */
    if (pwd == NULL || pwd[0] != '/' || stat(pwd, &a) < 0 || stat(".", &b) < 0 || a.st_ino != b.st_ino ||
        a.st_dev != b.st_dev) {
        if (getcwd(buf, sizeof(buf)) != NULL)
            setvar("PWD", buf, V_EXPORT);
    } else {
        var_setflags("PWD", V_EXPORT);
    }
}

static void run_startup_file(const char *path)
{
    jmp_buf jb, *saved = toplevel;

    if (access(path, R_OK) != 0)
        return;
    if (setjmp(jb) == 0) {
        toplevel = &jb;
        source_file(path, 0);
    } else {
        exec_unwind();
    }
    toplevel = saved;
    evalskip = 0;
}

static void main_loop(struct source *src)
{
    static struct parser p;
    static jmp_buf jb;

    parser_init(&p, src);
    if (setjmp(jb) != 0) {
        /* sh_abort: back to the prompt */
        exec_unwind();
        arena_free(p.arena);
        p.arena = arena_new();
        p.have_tok = 0;
        p.record = NULL;
        p.heredocs = NULL;
        p.heredocs_tail = &p.heredocs;
        while (p.src->type == SRC_ALIAS) {
            struct source *s = p.src;

            p.src = s->prev;
            source_free(s);
        }
        p.src->nunget = 0;
        if (p.src->type == SRC_TTY)
            p.src->pos = p.src->len;
    }
    toplevel = &jb;
    for (;;) {
        struct node *n;

        if (opt.interactive) {
            jobs_notify();
            flushall();
        }
        n = parse_command(&p);
        if (n == PARSE_EOF) {
            /* The end of the input may be a hangup: its trap comes first */
            traps_run_pending();
            break;
        }
        if (n == PARSE_ERROR) {
            if (!opt.interactive)
                sh_exit(2);
            laststatus = 2;
            continue;
        }
        if (n != NULL && !opt.noexec)
            exec_node(n, 0);
        evalskip = 0;
        arena_free(p.arena);
        p.arena = arena_new();
    }
    if (opt.interactive && !in_subshell && jobs_any_stopped())
        sh_warn("there are stopped jobs");
    sh_exit(laststatus);
}

static void usage(void)
{
    sh_warn("usage: sh [-abCefimnuvx] [-o option] [-c command [name [arg...]] | -s [arg...] | file [arg...]]");
    exit(2);
}

int main(int argc, char **argv, char **envp)
{
    static const char *cmdstr, *script;
    int i = 1, cflag = 0, iset = 0, mset = 0;
    struct source *src;

    /* system() in a careless set-id program must not give its privileges away */
    if (getegid() != getgid() && setgid(getgid()) < 0)
        return 126;
    if (geteuid() != getuid() && setuid(getuid()) < 0)
        return 126;
    rootpid = getpid();
    vars_init(envp);
    arg0 = argv[0] != NULL ? argv[0] : SH_NAME;
    if (arg0[0] == '-')
        opt.login = 1;

    for (; i < argc && (argv[i][0] == '-' || argv[i][0] == '+'); i++) {
        const char *a = argv[i];
        int on = a[0] == '-';

        if (strcmp(a, "--") == 0 || strcmp(a, "-") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "--login") == 0) {
            opt.login = 1;
            continue;
        }
        if (strcmp(a, "--version") == 0) {
            outs(&out1, "butosh 1.0 (POSIX sh for butos)\n");
            outflush(&out1);
            return 0;
        }
        for (int k = 1; a[k]; k++) {
            switch (a[k]) {
            case 'c':
                cflag = on;
                break;
            case 's':
                opt.stdin_cmds = on;
                break;
            case 'i':
                opt.interactive = on;
                iset = 1;
                break;
            case 'l':
                opt.login = on;
                break;
            case 'o':
                if (i + 1 >= argc) {
                    print_options(!on);
                    flushall();
                    return 0;
                }
                if (set_option_name(argv[++i], on) < 0)
                    usage();
                break;
            default:
                if (a[k] == 'm')
                    mset = 1;
                if (set_option_letter(a[k], on) < 0)
                    usage();
            }
        }
    }
    if (cflag) {
        if (i >= argc)
            usage();
        cmdstr = argv[i++];
        if (i < argc)
            arg0 = argv[i++];
    } else if (!opt.stdin_cmds && i < argc) {
        script = argv[i++];
        arg0 = (char *) script;
    }
    arg0 = xstrdup(arg0);
    params_set(argv + i, argc - i);
    if (!cflag && script == NULL)
        opt.stdin_cmds = 1;
    if (!iset)
        opt.interactive = !cflag && script == NULL && isatty(0) && isatty(2);
    if (opt.interactive && !mset)
        opt.monitor = 1;

    set_defaults();
    traps_init();
    if (opt.interactive) {
        signals_interactive(1);
        jobs_init();
        if (jobctl)
            signals_interactive(1);
    }

    if (opt.login) {
        const char *home = getvar("HOME");

        run_startup_file("/etc/profile");
        if (home != NULL) {
            struct str s;

            str_init(&s);
            str_adds(&s, home);
            str_adds(&s, "/.profile");
            run_startup_file(str_cstr(&s));
            str_free(&s);
        }
    }
    if (opt.interactive) {
        const char *env = getvar("ENV");

        if (env != NULL && *env) {
            char *path = expand_str(env);

            run_startup_file(path);
            free(path);
        }
        history_load();
    }

    if (cmdstr != NULL) {
        jmp_buf jb;

        if (setjmp(jb) == 0) {
            toplevel = &jb;
            sh_exit(eval_string(cmdstr, EV_EXIT));
        }
        sh_exit(laststatus);
    }
    if (script != NULL) {
        int fd = open(script, O_RDONLY);

        if (fd < 0) {
            sh_warn("%s: cannot open: %s", script, strerror(errno));
            return errno == ENOENT ? 127 : 126;
        }
        fd = fd_move_high(fd);
        src = source_fd(fd, 0);
        fd_register(&src->fd);
        script_name = arg0;
    } else if (opt.interactive) {
        src = source_tty();
    } else {
        src = source_fd(0, 1);
    }
    main_loop(src);
    return 0;
}
