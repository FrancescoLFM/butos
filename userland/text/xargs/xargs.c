/*
 * xargs - build and run command lines from standard input (POSIX: -E -I
 * -L -n -p -s -t -x; plus -0 -a -r -P from GNU). The command (default echo)
 * is run directly with execvp, no shell.
 *
 * Input items are separated by blanks and newlines, with '...', "..."
 * and backslash quoting (-0: NUL-terminated items, no quoting; -I: whole
 * lines; -a reads them from a file). Exit status: 0, 123 (a command exited 1-125), 124 (exited 255),
 * 125 (killed by a signal), 126 (not executable), 127 (not found).
 */
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int zflag, tflag, rflag, xflag, pflag;
static long max_args = -1, max_lines = -1, max_size = 65536, max_procs = 1;
static const char *repl, *eofstr;
static char **cmd;      /* initial command and arguments */
static int ncmd;
static int status;
static int running;
static int eof_seen;
static int at_eof;
static char *pending;
static int pending_le;

static void die(const char *msg, const char *arg)
{
    fputs("xargs: ", stderr);
    fprintf(stderr, msg, arg);
    fputc('\n', stderr);
    exit(1);
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL)
        die("%s", "out of memory");
    return p;
}

static long number(const char *s, const char *opt)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || v < 0) {
        fprintf(stderr, "xargs: invalid number \"%s\" for -%s option\n", s, opt);
        exit(1);
    }
    return v;
}

/* ---- reading items ---- */

static char *item;
static size_t itemlen, itemcap;
static int line_end;    /* the item ended a (non-continued) line */

static void item_add(int c)
{
    if (itemlen + 2 > itemcap) {
        itemcap = itemcap ? itemcap * 2 : 128;
        item = xrealloc(item, itemcap);
    }
    item[itemlen++] = (char) c;
    item[itemlen] = '\0';
}

/* Reads the next item; returns 0 at the end of input */
static int next_item(void)
{
    int c, quote = 0, got = 0;

    itemlen = 0;
    item_add(0);
    itemlen = 0;
    line_end = 0;
    if (eof_seen)
        return 0;
    if (zflag) {
        while ((c = getchar()) != EOF && c != '\0') {
            item_add(c);
            got = 1;
        }
        if (!got && c == EOF)
            return 0;
        item_add(0);
        itemlen--;
        line_end = 1;
        return 1;
    }
    if (repl != NULL) {
        /* -I: one line per item, leading blanks removed */
        for (;;) {
            while ((c = getchar()) == ' ' || c == '\t')
                ;
            if (c == EOF)
                return 0;
            if (c == '\n')
                continue;
            break;
        }
        while (c != EOF && c != '\n') {
            item_add(c);
            c = getchar();
        }
        line_end = 1;
        if (eofstr != NULL && strcmp(item, eofstr) == 0) {
            eof_seen = 1;
            return 0;
        }
        return 1;
    }
    /* skip blanks */
    while ((c = getchar()) == ' ' || c == '\t' || c == '\n')
        ;
    if (c == EOF)
        return 0;
    for (;; c = getchar()) {
        if (c == EOF) {
            if (quote)
                die("unmatched %s quote", quote == '"' ? "double" : "single");
            break;
        }
        if (quote) {
            if (c == quote)
                quote = 0;
            else if (c == '\n')
                die("unmatched %s quote", quote == '"' ? "double" : "single");
            else
                item_add(c);
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            got = 1;
            continue;
        }
        if (c == '\\') {
            c = getchar();
            if (c == EOF)
                break;
            item_add(c);
            continue;
        }
        if (c == ' ' || c == '\t') {
            /* a line continues when it ends with a blank (-L) */
            int d;

            while ((d = getchar()) == ' ' || d == '\t')
                ;
            if (d == '\n')
                line_end = 0;
            else if (d != EOF)
                ungetc(d, stdin);
            break;
        }
        if (c == '\n') {
            line_end = 1;
            break;
        }
        item_add(c);
    }
    if (eofstr != NULL && strcmp(item, eofstr) == 0) {
        eof_seen = 1;
        return 0;
    }
    return 1;
}

/* ---- running ---- */

static void reap(int block)
{
    int st;
    pid_t pid;

    while (running > 0 && (pid = waitpid(-1, &st, block ? 0 : WNOHANG)) > 0) {
        running--;
        if (WIFEXITED(st)) {
            int code = WEXITSTATUS(st);

            if (code == 255) {
                fprintf(stderr, "xargs: command exited with status 255; aborting\n");
                while (running > 0 && wait(NULL) > 0)
                    running--;
                exit(124);
            }
            if (code == 126 || code == 127) {
                if (status == 0 || status == 123)
                    status = code;
            } else if (code != 0 && status == 0) {
                status = 123;
            }
        } else if (WIFSIGNALED(st)) {
            fprintf(stderr, "xargs: command terminated by signal %d\n", WTERMSIG(st));
            exit(125);
        }
        block = 0;
    }
}

static int ask(char **argv)
{
    static FILE *tty;
    char ans[32];

    if (tty == NULL && (tty = fopen("/dev/tty", "r")) == NULL)
        die("%s", "can't open /dev/tty");
    for (int i = 0; argv[i]; i++)
        fprintf(stderr, "%s%s", i ? " " : "", argv[i]);
    fputs(" ?...", stderr);
    fflush(stderr);
    if (fgets(ans, sizeof(ans), tty) == NULL)
        return 0;
    return ans[0] == 'y' || ans[0] == 'Y';
}

static void run(char **argv)
{
    pid_t pid;

    if (tflag || pflag) {
        if (pflag) {
            if (!ask(argv))
                return;
        } else {
            for (int i = 0; argv[i]; i++)
                fprintf(stderr, "%s%s", i ? " " : "", argv[i]);
            fputc('\n', stderr);
        }
    }
    while (running >= max_procs)
        reap(1);
    fflush(stdout);
    pid = fork();
    if (pid < 0)
        die("fork: %s", strerror(errno));
    if (pid == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "xargs: %s: %s\n", argv[0], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    running++;
}

/* Replaces every repl in s by val */
static char *subst(const char *s, const char *val)
{
    size_t rl = strlen(repl), vl = strlen(val), n = 1;
    char *r, *o;

    for (const char *p = s; *p;) {
        if (strncmp(p, repl, rl) == 0 && rl > 0) {
            n += vl;
            p += rl;
        } else {
            n++;
            p++;
        }
    }
    r = o = xrealloc(NULL, n);
    while (*s) {
        if (rl > 0 && strncmp(s, repl, rl) == 0) {
            memcpy(o, val, vl);
            o += vl;
            s += rl;
        } else {
            *o++ = *s++;
        }
    }
    *o = '\0';
    return r;
}

int main(int argc, char **argv)
{
    static char *echo_cmd[] = { "echo", NULL };
    char **args = NULL;
    int nargs = 0, capargs = 0, c, ran = 0;
    size_t base_size = 0, size;
    long lines;

    while ((c = getopt(argc, argv, "+0a:E:I:L:n:P:prs:txe::i::l::")) != -1) {
        switch (c) {
        case '0': zflag = 1; break;
        case 'a':
            if (freopen(optarg, "r", stdin) == NULL)
                die("%s: cannot open", optarg);
            break;
        case 'E': eofstr = optarg; break;
        case 'e': eofstr = optarg; break;
        case 'I': repl = optarg; max_lines = 1; max_args = -1; xflag = 1; break;
        case 'i': repl = optarg ? optarg : "{}"; max_lines = 1; max_args = -1; xflag = 1; break;
        case 'L': max_lines = number(optarg, "L"); max_args = -1; break;
        case 'l': max_lines = optarg ? number(optarg, "l") : 1; max_args = -1; break;
        case 'n': max_args = number(optarg, "n"); max_lines = -1; break;
        case 'P': max_procs = number(optarg, "P"); break;
        case 'p': pflag = 1; tflag = 1; break;
        case 'r': rflag = 1; break;
        case 's': max_size = number(optarg, "s"); break;
        case 't': tflag = 1; break;
        case 'x': xflag = 1; break;
        default:
            fprintf(stderr, "usage: xargs [-0prtx] [-a file] [-E eof] [-I repl] [-L n] [-n n] [-P n] [-s size] "
                            "[command [arg...]]\n");
            return 1;
        }
    }
    if (max_procs <= 0)
        max_procs = 64;
    if (max_args == 0 || max_lines == 0)
        die("%s", "value must be at least 1");
    cmd = argv + optind;
    ncmd = argc - optind;
    if (ncmd == 0) {
        cmd = echo_cmd;
        ncmd = 1;
    }
    for (int i = 0; i < ncmd; i++)
        base_size += strlen(cmd[i]) + 1;
    if (base_size > (size_t) max_size)
        die("%s", "command too long");

    if (repl != NULL) {
        while (next_item()) {
            char **v = xrealloc(NULL, (size_t) (ncmd + 1) * sizeof(*v));

            for (int i = 0; i < ncmd; i++)
                v[i] = subst(cmd[i], item);
            v[ncmd] = NULL;
            run(v);
            ran = 1;
            for (int i = 0; i < ncmd; i++)
                free(v[i]);
            free(v);
        }
        reap(1);
        while (running > 0)
            reap(1);
        return status;
    }

    for (;;) {
        int got = 0;

        nargs = 0;
        size = base_size;
        lines = 0;
        for (int i = 0; i < ncmd; i++) {
            if (nargs + 2 > capargs) {
                capargs = capargs ? capargs * 2 : 64;
                args = xrealloc(args, (size_t) capargs * sizeof(*args));
            }
            args[nargs++] = cmd[i];
        }
        for (;;) {
            char *it;
            int le;
            size_t len;

            if (pending != NULL) {
                it = pending;
                le = pending_le;
                pending = NULL;
            } else if (!at_eof && next_item()) {
                it = strdup(item);
                le = line_end;
            } else {
                at_eof = 1;
                break;
            }
            len = strlen(it) + 1;
            if (size + len > (size_t) max_size) {
                if (got == 0)
                    die("%s", "argument line too long");
                pending = it;
                pending_le = le;
                break;
            }
            if (nargs + 2 > capargs) {
                capargs = capargs ? capargs * 2 : 64;
                args = xrealloc(args, (size_t) capargs * sizeof(*args));
            }
            args[nargs++] = it;
            got++;
            size += len;
            if (le)
                lines++;
            if ((max_args > 0 && got >= max_args) || (max_lines > 0 && lines >= max_lines))
                break;
        }
        args[nargs] = NULL;
        if (got > 0 || (!ran && !rflag)) {
            run(args);
            ran = 1;
        }
        for (int i = ncmd; i < nargs; i++)
            free(args[i]);
        if (at_eof && pending == NULL)
            break;
    }
    while (running > 0)
        reap(1);
    return status;
}
