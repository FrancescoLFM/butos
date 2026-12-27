/* Evaluation of the syntax tree, redirections, command search and execution */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>

int laststatus;
int funcnest;
int loopnest;
int evalskip;
int skipcount;
int in_subshell;
static int tested_depth;     /* inside a function called in a tested context */

/* ------------------------------------------------------------------ fd bookkeeping */

struct savedfd {
    int fd;
    int saved;      /* -1: fd was closed */
};

static struct savedfd *saves;
static int nsaves, capsaves;

/* Internal descriptors (script being read, tty) that user redirections must not clobber */
static int *internal_fds[8];

void fd_register(int *p)
{
    for (int i = 0; i < 8; i++)
        if (internal_fds[i] == NULL) {
            internal_fds[i] = p;
            return;
        }
}

void fd_unregister(int *p)
{
    for (int i = 0; i < 8; i++)
        if (internal_fds[i] == p)
            internal_fds[i] = NULL;
}

int fd_move_high(int fd)
{
    int n;

    if (fd < 0)
        return fd;
    n = fcntl(fd, F_DUPFD, 10);
    if (n < 0)
        return fd;
    fcntl(n, F_SETFD, FD_CLOEXEC);
    close(fd);
    return n;
}

/* fd is about to be overwritten by a redirection: move internal users away */
static void fd_reclaim(int fd)
{
    for (int i = 0; i < 8; i++) {
        if (internal_fds[i] != NULL && *internal_fds[i] == fd) {
            int n = fcntl(fd, F_DUPFD, 10);

            if (n >= 0) {
                fcntl(n, F_SETFD, FD_CLOEXEC);
                *internal_fds[i] = n;
            }
        }
    }
    for (int i = 0; i < nsaves; i++) {
        if (saves[i].saved == fd) {
            int n = fcntl(fd, F_DUPFD, 10);

            if (n >= 0) {
                fcntl(n, F_SETFD, FD_CLOEXEC);
                saves[i].saved = n;
            }
        }
    }
}

int redir_mark(void)
{
    return nsaves;
}

static void save_fd(int fd)
{
    int s;

    if (nsaves == capsaves) {
        capsaves = capsaves ? capsaves * 2 : 16;
        saves = xrealloc(saves, sizeof(*saves) * (size_t) capsaves);
    }
    s = fcntl(fd, F_DUPFD, 10);
    if (s >= 0)
        fcntl(s, F_SETFD, FD_CLOEXEC);
    saves[nsaves].fd = fd;
    saves[nsaves].saved = s;
    nsaves++;
}

void redir_restore(int mark)
{
    flushall();
    while (nsaves > mark) {
        struct savedfd *s = &saves[--nsaves];

        if (s->saved >= 0) {
            dup2(s->saved, s->fd);
            close(s->saved);
        } else {
            close(s->fd);
        }
    }
}

void redir_forget(int mark)
{
    while (nsaves > mark) {
        struct savedfd *s = &saves[--nsaves];

        if (s->saved >= 0)
            close(s->saved);
    }
}

static int heredoc_fd(struct redir *r)
{
    char *body = r->expand ? expand_heredoc(r->body) : xstrdup(r->body);
    size_t len = strlen(body);
    int fds[2];

    if (pipe(fds) < 0) {
        free(body);
        sh_warn("pipe: %s", strerror(errno));
        return -1;
    }
    if (len <= 4096) {
        (void) !write(fds[1], body, len);
    } else {
        pid_t pid;

        flushall();
        pid = fork();
        if (pid == 0) {
            const char *p = body;

            close(fds[0]);
            signal(SIGPIPE, SIG_DFL);
            while (len > 0) {
                ssize_t n = write(fds[1], p, len);

                if (n <= 0)
                    break;
                p += n;
                len -= (size_t) n;
            }
            _exit(0);
        }
    }
    close(fds[1]);
    free(body);
    return fds[0];
}

static int parse_fdnum(const char *s)
{
    int n = 0;

    if (*s == '\0')
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > 10000)
            return -1;
        n = n * 10 + (*s - '0');
    }
    return n;
}

/* Opens the source of a redirection: an fd, -2 to close the target, -1 on error.
   *dup is set when the returned fd must not be closed after dup2 */
static int redir_open(struct redir *r, int *dup)
{
    char *word;
    int fd = -1, flags = 0;

    *dup = 0;
    if (r->type == R_HEREDOC)
        return heredoc_fd(r);
    word = expand_str(r->word);
    switch (r->type) {
    case R_IN:
        flags = O_RDONLY;
        break;
    case R_OUT:
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        if (opt.noclobber) {
            struct stat st;

            if (stat(word, &st) == 0 && S_ISREG(st.st_mode)) {
                sh_warn("%s: cannot overwrite existing file", word);
                free(word);
                return -1;
            }
        }
        break;
    case R_CLOBBER:
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        break;
    case R_APPEND:
        flags = O_WRONLY | O_CREAT | O_APPEND;
        break;
    case R_RDWR:
        flags = O_RDWR | O_CREAT;
        break;
    case R_DUPIN:
    case R_DUPOUT:
        if (strcmp(word, "-") == 0) {
            free(word);
            return -2;
        }
        fd = parse_fdnum(word);
        if (fd < 0 || fcntl(fd, F_GETFD) < 0) {
            sh_warn("%s: bad file descriptor", word);
            free(word);
            return -1;
        }
        free(word);
        *dup = 1;
        return fd;
    }
    fd = open(word, flags, 0666);
    if (fd < 0) {
        sh_warn("%s: %s", word, strerror(errno));
        free(word);
        return -1;
    }
    free(word);
    return fd;
}

int redir_apply(struct redir *r, int save)
{
    for (; r != NULL; r = r->next) {
        int isdup, src = redir_open(r, &isdup);

        if (src == -1)
            return -1;
        if (src == r->fd && !isdup) {
            /* opened right on the target (it was closed) */
            if (save) {
                if (nsaves == capsaves) {
                    capsaves = capsaves ? capsaves * 2 : 16;
                    saves = xrealloc(saves, sizeof(*saves) * (size_t) capsaves);
                }
                saves[nsaves].fd = r->fd;
                saves[nsaves].saved = -1;
                nsaves++;
            }
            continue;
        }
        if (src == r->fd && isdup)
            continue;
        flushall();
        fd_reclaim(r->fd);
        if (save)
            save_fd(r->fd);
        if (src == -2) {
            close(r->fd);
        } else {
            dup2(src, r->fd);
            if (!isdup)
                close(src);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ command search */

char *find_in_path(const char *name, const char *path, int *err)
{
    struct str s;

    *err = ENOENT;
    if (path == NULL)
        path = "/bin:/usr/bin:/sbin:/usr/sbin";
    str_init(&s);
    for (;;) {
        const char *colon = strchr(path, ':');
        size_t n = colon ? (size_t) (colon - path) : strlen(path);
        struct stat st;

        s.len = 0;
        if (n == 0)
            str_addc(&s, '.');
        else
            str_addn(&s, path, n);
        str_addc(&s, '/');
        str_adds(&s, name);
        str_cstr(&s);
        if (stat(s.s, &st) == 0 && S_ISREG(st.st_mode)) {
            if (access(s.s, X_OK) == 0)
                return str_release(&s);
            *err = EACCES;
        }
        if (colon == NULL)
            break;
        path = colon + 1;
    }
    str_free(&s);
    return NULL;
}

int command_type(const char *name, char **path_out, int skip_funcs)
{
    const struct builtin *b = builtin_lookup(name);
    int err;

    if (path_out != NULL)
        *path_out = NULL;
    if (b != NULL && b->special)
        return CMD_SPECIAL;
    if (!skip_funcs && func_lookup(name) != NULL)
        return CMD_FUNCTION;
    if (b != NULL)
        return CMD_BUILTIN;
    if (strchr(name, '/') != NULL) {
        if (access(name, X_OK) == 0) {
            if (path_out != NULL)
                *path_out = xstrdup(name);
            return CMD_EXTERNAL;
        }
        return CMD_NOTFOUND;
    }
    {
        char *p = find_in_path(name, getvar("PATH"), &err);

        if (p == NULL)
            return CMD_NOTFOUND;
        if (path_out != NULL)
            *path_out = p;
        else
            free(p);
        return CMD_EXTERNAL;
    }
}

void shell_exec(char **argv, char **envp)
{
    char *path = argv[0];
    int err = ENOENT;

    flushall();
    if (strchr(argv[0], '/') == NULL) {
        path = find_in_path(argv[0], getvar("PATH"), &err);
        if (path == NULL) {
            if (err == EACCES) {
                sh_warn("%s: permission denied", argv[0]);
                _exit(126);
            }
            sh_warn("%s: not found", argv[0]);
            _exit(127);
        }
    }
    execve(path, argv, envp);
    err = errno;
    if (err == ENOEXEC) {
        /* No #!: a shell script */
        int argc = 0;
        char **nargv;

        while (argv[argc] != NULL)
            argc++;
        nargv = xmalloc(sizeof(char *) * (size_t) (argc + 2));
        nargv[0] = "sh";
        nargv[1] = path;
        for (int i = 1; i <= argc; i++)
            nargv[i + 1] = argv[i];
        execve("/bin/sh", nargv, envp);
        err = errno;
    }
    sh_warn("%s: %s", argv[0], strerror(err));
    _exit(err == ENOENT || err == ENOTDIR ? 127 : 126);
}

/* ------------------------------------------------------------------ subshells */

void subshell_enter(int bg)
{
    int had_jobctl = jobctl;

    in_subshell++;
    jobctl = 0;
    opt.interactive = 0;
    signals_child_default(bg && !had_jobctl);
    traps_reset_subshell();
    jobs_forget_all();
    if (ttyfd >= 0) {
        fd_unregister(&ttyfd);
        close(ttyfd);
        ttyfd = -1;
    }
}

/* ------------------------------------------------------------------ evaluation */

static void xtrace(struct node *n, char **argv)
{
    const char *ps4 = getvar("PS4");
    char *p = expand_prompt_str(ps4 != NULL ? ps4 : "+ ");

    outs(&out2, p);
    free(p);
    for (int i = 0; i < n->cmd.nassigns; i++) {
        outs(&out2, n->cmd.assigns[i]);
        outc(&out2, ' ');
    }
    for (int i = 0; argv[i] != NULL; i++) {
        if (i > 0)
            outc(&out2, ' ');
        outquoted(&out2, argv[i]);
    }
    outc(&out2, '\n');
}

/* Parameter stack of function calls (unwound by sh_abort) */
static struct params *pstack;
static int pdepth, pcap;

static int call_function(struct func *f, int argc, char **argv, int flags)
{
    int st, saved_loop = loopnest;

    if (funcnest > 1000)
        sh_error("%s: function nesting too deep", argv[0]);
    if (pdepth == pcap) {
        pcap = pcap ? pcap * 2 : 8;
        pstack = xrealloc(pstack, sizeof(*pstack) * (size_t) pcap);
    }
    pstack[pdepth++] = posparams;
    posparams.argc = 0;
    posparams.argv = NULL;
    params_set(argv + 1, argc - 1);
    f->refs++;
    scope_push();
    funcnest++;
    loopnest = 0;
    if (flags & EV_TESTED)
        tested_depth++;
    st = exec_node(f->body, flags & EV_TESTED);
    if (flags & EV_TESTED)
        tested_depth--;
    if (evalskip)
        evalskip = 0;
    loopnest = saved_loop;
    funcnest--;
    scope_pop();
    params_free(&posparams);
    posparams = pstack[--pdepth];
    func_release(f);
    return st;
}

/* Restores the shell state after sh_abort jumped back to the prompt */
void exec_unwind(void)
{
    redir_restore(0);
    scope_unwind(0);
    if (pdepth > 0) {
        params_free(&posparams);
        posparams = pstack[0];
        for (int i = 1; i < pdepth; i++)
            params_free(&pstack[i]);
        pdepth = 0;
    }
    funcnest = 0;
    loopnest = 0;
    evalskip = 0;
    tested_depth = 0;
    {
        extern int in_trap;

        in_trap = 0;
    }
}

static void child_exec(struct node *n, char **argv)
{
    char **envp;

    if (redir_apply(n->redirs, 0) < 0)
        _exit(1);
    for (int i = 0; i < n->cmd.nassigns; i++)
        if (assign_word(n->cmd.assigns[i], V_EXPORT) < 0)
            _exit(1);
    envp = build_env();
    shell_exec(argv, envp);
}

static int exec_simple(struct node *n, int flags)
{
    struct strv args;
    char **argv;
    int argc, st = 0, kind, mark;
    const struct builtin *b;
    struct func *f = NULL;
    char *path = NULL;

    cur_lineno = n->lineno;
    cmdsubst_status = -1;
    strv_init(&args);
    expand_fields(n->cmd.words, n->cmd.nwords, &args);
    argc = args.n;
    argv = strv_finish(&args);
    if (opt.xtrace)
        xtrace(n, argv);

    if (argc == 0) {
        for (int i = 0; i < n->cmd.nassigns; i++) {
            if (assign_word(n->cmd.assigns[i], 0) < 0) {
                st = 1;
                if (!opt.interactive) {
                    free_argv(argv);
                    sh_exit(1);
                }
            }
        }
        if (n->redirs != NULL) {
            mark = redir_mark();
            if (redir_apply(n->redirs, 1) < 0)
                st = 1;
            redir_restore(mark);
        }
        if (st == 0 && cmdsubst_status >= 0)
            st = cmdsubst_status;
        free_argv(argv);
        return st;
    }

    b = builtin_lookup(argv[0]);
    if (b != NULL && b->special)
        kind = CMD_SPECIAL;
    else if ((f = func_lookup(argv[0])) != NULL)
        kind = CMD_FUNCTION;
    else if (b != NULL)
        kind = CMD_BUILTIN;
    else
        kind = CMD_EXTERNAL;

    switch (kind) {
    case CMD_SPECIAL: {
        int is_exec = strcmp(argv[0], "exec") == 0;

        mark = redir_mark();
        if (redir_apply(n->redirs, 1) < 0) {
            redir_restore(mark);
            if (!opt.interactive)
                sh_exit(1);
            st = 1;
            break;
        }
        for (int i = 0; i < n->cmd.nassigns; i++)
            if (assign_word(n->cmd.assigns[i], is_exec ? V_EXPORT : 0) < 0 && !opt.interactive)
                sh_exit(1);
        st = run_builtin(b, argc, argv);
        if (is_exec && argc == 1)
            redir_forget(mark);
        else
            redir_restore(mark);
        break;
    }
    case CMD_FUNCTION:
    case CMD_BUILTIN:
        if (n->cmd.nassigns > 0) {
            scope_push();
            for (int i = 0; i < n->cmd.nassigns; i++) {
                const char *eq = strchr(n->cmd.assigns[i], '=');
                char *name = xstrndup(n->cmd.assigns[i], (size_t) (eq - n->cmd.assigns[i]));

                scope_local(name);
                free(name);
                assign_word(n->cmd.assigns[i], V_EXPORT);
            }
        }
        mark = redir_mark();
        if (redir_apply(n->redirs, 1) < 0)
            st = 1;
        else if (kind == CMD_FUNCTION)
            st = call_function(f, argc, argv, flags);
        else
            st = run_builtin(b, argc, argv);
        redir_restore(mark);
        if (n->cmd.nassigns > 0)
            scope_pop();
        break;
    default:
        if (strchr(argv[0], '/') == NULL) {
            int err;

            path = find_in_path(argv[0], getvar("PATH"), &err);
            if (path == NULL) {
                mark = redir_mark();
                if (redir_apply(n->redirs, 1) == 0) {
                    if (err == EACCES)
                        sh_warn("%s: permission denied", argv[0]);
                    else
                        sh_warn("%s: not found", argv[0]);
                }
                redir_restore(mark);
                st = err == EACCES ? 126 : 127;
                break;
            }
            /* argv[0] stays the name the user typed; the child searches again */
            free(path);
        }
        if ((flags & EV_EXIT) && trap_action(0) == NULL) {
            child_exec(n, argv);
        } else {
            struct job *j = job_new();

            job_set_cmd(j, n);
            if (job_fork(j, 1) == 0)
                child_exec(n, argv);
            st = job_wait(j);
        }
        break;
    }
    free_argv(argv);
    return st;
}

static int exec_pipeline(struct node *n, int bg)
{
    struct job *j = job_new();
    int prev = -1, pfd[2] = { -1, -1 };
    pid_t pid = 0;

    job_set_cmd(j, n);
    j->bg = bg;
    for (int i = 0; i < n->pipe.n; i++) {
        if (i < n->pipe.n - 1 && pipe(pfd) < 0) {
            sh_warn("pipe: %s", strerror(errno));
            break;
        }
        pid = job_fork(j, !bg);
        if (pid == 0) {
            if (prev >= 0) {
                dup2(prev, 0);
                close(prev);
            } else if (bg && !jobctl) {
                int nul = open("/dev/null", O_RDONLY);

                if (nul >= 0 && nul != 0) {
                    dup2(nul, 0);
                    close(nul);
                }
            }
            if (i < n->pipe.n - 1) {
                close(pfd[0]);
                if (pfd[1] != 1) {
                    dup2(pfd[1], 1);
                    close(pfd[1]);
                }
            }
            sh_exit(exec_node(n->pipe.cmds[i], EV_EXIT));
        }
        if (prev >= 0)
            close(prev);
        if (i < n->pipe.n - 1) {
            close(pfd[1]);
            prev = pfd[0];
        }
    }
    if (bg) {
        lastbgpid = pid;
        if (opt.interactive && !in_subshell)
            outfmt(&out2, "[%d] %d\n", j->id, (int) pid);
        return 0;
    }
    return job_wait(j);
}

static int exec_background(struct node *n)
{
    struct job *j;
    pid_t pid;

    if (n->type == N_PIPE)
        return exec_pipeline(n, 1);
    j = job_new();
    job_set_cmd(j, n);
    j->bg = 1;
    pid = job_fork(j, 0);
    if (pid == 0) {
        if (!jobctl) {
            int nul = open("/dev/null", O_RDONLY);

            if (nul >= 0 && nul != 0) {
                dup2(nul, 0);
                close(nul);
            }
        }
        sh_exit(exec_node(n, EV_EXIT));
    }
    lastbgpid = pid;
    if (opt.interactive && !in_subshell)
        outfmt(&out2, "[%d] %d\n", j->id, (int) pid);
    return 0;
}

/* After a loop body: 1 = leave the loop */
static int loop_skip(void)
{
    if (evalskip == SKIP_BREAK || evalskip == SKIP_CONTINUE) {
        int kind = evalskip;

        if (--skipcount > 0)
            return 1;
        evalskip = 0;
        return kind == SKIP_BREAK;
    }
    return evalskip != 0;
}

static int exec_loop(struct node *n, int flags)
{
    int st = 0;

    loopnest++;
    for (;;) {
        int c = exec_node(n->loop.cond, (flags | EV_TESTED) & ~EV_EXIT);

        if (evalskip) {
            if (loop_skip())
                break;
            continue;
        }
        if (n->type == N_WHILE ? c != 0 : c == 0)
            break;
        st = exec_node(n->loop.body, flags & ~EV_EXIT);
        if (evalskip && loop_skip())
            break;
    }
    loopnest--;
    return st;
}

static int exec_for(struct node *n, int flags)
{
    struct strv items;
    int st = 0;

    strv_init(&items);
    if (n->nfor.has_in)
        expand_fields(n->nfor.words, n->nfor.nwords, &items);
    else
        for (int i = 0; i < posparams.argc; i++)
            strv_add(&items, xstrdup(posparams.argv[i]));
    loopnest++;
    for (int i = 0; i < items.n; i++) {
        if (setvar(n->nfor.var, items.v[i], 0) < 0) {
            strv_free(&items);
            loopnest--;
            sh_error("%s: is read only", n->nfor.var);
        }
        st = exec_node(n->nfor.body, flags & ~EV_EXIT);
        if (evalskip && loop_skip())
            break;
    }
    loopnest--;
    strv_free(&items);
    return st;
}

static int exec_case(struct node *n, int flags)
{
    char *w = expand_str(n->ncase.word);
    int st = 0;

    for (struct caseitem *it = n->ncase.items; it != NULL; it = it->next) {
        int match = 0;

        for (int i = 0; i < it->npats && !match; i++) {
            char *p = expand_pattern(it->pats[i]);

            match = pmatch(p, w);
            free(p);
        }
        if (match) {
            st = exec_node(it->body, flags);
            while (it->fallthrough && it->next != NULL && !evalskip) {
                it = it->next;
                st = exec_node(it->body, flags);
            }
            break;
        }
    }
    free(w);
    return st;
}

static int exec_subshell(struct node *n, int flags)
{
    struct job *j;

    if (flags & EV_EXIT) {
        if (redir_apply(n->redirs, 0) < 0)
            return 1;
        return exec_node(n->bin.left, EV_EXIT);
    }
    j = job_new();
    job_set_cmd(j, n);
    if (job_fork(j, 1) == 0) {
        if (flags & EV_TESTED)
            tested_depth++;     /* set -e stays off in "(...) || cmd" */
        if (redir_apply(n->redirs, 0) < 0)
            _exit(1);
        sh_exit(exec_node(n->bin.left, EV_EXIT));
    }
    return job_wait(j);
}

static int exec_inner(struct node *n, int flags)
{
    int st = 0;

    switch (n->type) {
    case N_CMD:
        return exec_simple(n, flags);
    case N_PIPE:
        return exec_pipeline(n, 0);
    case N_AND:
    case N_OR:
        st = exec_node(n->bin.left, (flags | EV_TESTED) & ~EV_EXIT);
        if (evalskip)
            return st;
        if ((st == 0) == (n->type == N_AND))
            st = exec_node(n->bin.right, flags);
        return st;
    case N_SEQ:
        exec_node(n->bin.left, flags & ~EV_EXIT);
        if (evalskip)
            return laststatus;
        return exec_node(n->bin.right, flags);
    case N_BG:
        return exec_background(n->bin.left);
    case N_NOT:
        st = exec_node(n->bin.left, (flags | EV_TESTED) & ~EV_EXIT);
        return !st;
    case N_SUBSHELL:
        return exec_subshell(n, flags);
    case N_FUNC:
        func_define(n->func.name, n->func.body);
        return 0;
    default:
        break;
    }

    /* Compound commands with their own redirections */
    {
        int mark = redir_mark();

        if (n->redirs != NULL && redir_apply(n->redirs, 1) < 0) {
            redir_restore(mark);
            return 1;
        }
        switch (n->type) {
        case N_GROUP:
            st = exec_node(n->bin.left, n->redirs ? flags & ~EV_EXIT : flags);
            break;
        case N_IF: {
            int c = exec_node(n->nif.cond, (flags | EV_TESTED) & ~EV_EXIT);

            if (evalskip)
                st = c;
            else if (c == 0)
                st = exec_node(n->nif.then, n->redirs ? flags & ~EV_EXIT : flags);
            else if (n->nif.els != NULL)
                st = exec_node(n->nif.els, n->redirs ? flags & ~EV_EXIT : flags);
            else
                st = 0;
            break;
        }
        case N_WHILE:
        case N_UNTIL:
            st = exec_loop(n, flags);
            break;
        case N_FOR:
            st = exec_for(n, flags);
            break;
        case N_CASE:
            st = exec_case(n, flags);
            break;
        }
        redir_restore(mark);
    }
    return st;
}

int exec_node(struct node *n, int flags)
{
    int st;

    if (n == NULL)
        return laststatus = 0;
    if (pending_signals)
        traps_run_pending();
    check_interrupt();
    if (opt.noexec)
        return 0;
    st = exec_inner(n, flags);
    laststatus = st;
    if (pending_signals)
        traps_run_pending();
    if (opt.errexit && st != 0 && !(flags & EV_TESTED) && tested_depth == 0 && !evalskip &&
        (n->type == N_CMD || n->type == N_PIPE || n->type == N_SUBSHELL))
        sh_exit(st);
    return st;
}

int eval_source(struct source *src, int flags)
{
    struct parser p;
    int st = 0;

    parser_init(&p, src);
    for (;;) {
        struct node *n = parse_command(&p);

        if (n == PARSE_EOF)
            break;
        if (n == PARSE_ERROR) {
            st = laststatus = 2;
            break;
        }
        if (n != NULL) {
            int f = (flags & EV_EXIT) && source_at_eof(&p) ? flags : (flags & ~EV_EXIT);

            st = exec_node(n, f);
        }
        arena_free(p.arena);
        p.arena = arena_new();
        if (evalskip)
            break;
    }
    parser_done(&p);
    return st;
}

int eval_string(const char *s, int flags)
{
    struct source *src = source_string(s, strlen(s));
    int st = eval_source(src, flags);

    source_free(src);
    return st;
}

int source_file(const char *path, int must_exist)
{
    int fd = open(path, O_RDONLY);
    struct source *src;
    const char *saved_name = script_name;
    int saved_line = cur_lineno, st;

    if (fd < 0) {
        if (must_exist)
            sh_warn("%s: %s", path, strerror(errno));
        return must_exist ? -1 : 0;
    }
    fd = fd_move_high(fd);
    src = source_fd(fd, 0);
    fd_register(&src->fd);
    if (script_name != NULL)
        script_name = path;
    st = eval_source(src, 0);
    script_name = saved_name;
    cur_lineno = saved_line;
    fd_unregister(&src->fd);
    close(src->fd);
    source_free(src);
    if (evalskip == SKIP_RETURN)
        evalskip = 0;
    return st;
}
