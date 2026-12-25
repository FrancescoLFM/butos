/*
 * find - walk file hierarchies evaluating an expression (POSIX, plus the
 * GNU -maxdepth -mindepth -iname -ipath -empty -delete -print0 -mmin
 * -quit -true -false -not -and -or).
 *
 * The expression is parsed into a tree (! binds tighter than -a, -a than
 * -o, adjacent primaries are joined by -a). Without an action (-print,
 * -print0, -exec, -ok, -delete, -quit) the whole expression is followed
 * by -print. -exec ... {} + collects paths and runs the command in batches.
 */
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    N_AND, N_OR, N_NOT, N_TRUE, N_FALSE, N_NAME, N_INAME, N_PATH, N_IPATH, N_TYPE, N_SIZE, N_MTIME,
    N_MMIN, N_NEWER, N_EMPTY, N_PRUNE, N_PRINT, N_PRINT0, N_EXEC, N_OK, N_DELETE, N_PERM, N_LINKS,
    N_QUIT, N_USER, N_GROUP, N_NOUSER
};

struct node {
    int type;
    struct node *l, *r;
    const char *arg;
    long long num;
    int cmp;            /* -1 less (-n), 0 exactly, 1 more (+n) */
    int unit;           /* -size unit in bytes (0: 512-byte blocks) */
    char **argv;        /* -exec */
    int argc;
    int plus;           /* -exec ... + */
    char **batch;       /* collected paths */
    int nbatch;
    size_t batch_bytes;
    time_t t;           /* -newer */
};

static char **toks;
static int ntoks, tpos;
static int have_action;
static int follow;              /* 0 none, 1 -H, 2 -L */
static int depth_first, maxdepth = -1, mindepth;
static int status;
static int quit;
static time_t now;
static struct node *root;

/* per-file state */
static const char *cur_path;
static struct stat cur_st;
static int cur_depth;
static int pruned;

static __attribute__((noreturn)) void die(const char *fmt, const char *arg)
{
    fputs("find: ", stderr);
    fprintf(stderr, fmt, arg);
    fputc('\n', stderr);
    exit(1);
}

static void *xmalloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);

    if (p == NULL)
        die("%s", "out of memory");
    return p;
}

static struct node *mk(int type)
{
    struct node *n = xmalloc(sizeof(*n));

    n->type = type;
    return n;
}

static const char *need_arg(const char *opt)
{
    if (tpos >= ntoks)
        die("missing argument to `%s'", opt);
    return toks[tpos++];
}

static void parse_num(struct node *n, const char *s, int is_size)
{
    char *end;

    n->cmp = 0;
    if (*s == '+') {
        n->cmp = 1;
        s++;
    } else if (*s == '-') {
        n->cmp = -1;
        s++;
    }
    if (*s < '0' || *s > '9')
        die("invalid argument `%s'", s);
    n->num = strtoll(s, &end, 10);
    n->unit = 0;
    if (is_size && *end) {
        switch (*end++) {
        case 'c': n->unit = 1; break;
        case 'w': n->unit = 2; break;
        case 'b': n->unit = 512; break;
        case 'k': n->unit = 1024; break;
        case 'M': n->unit = 1024 * 1024; break;
        case 'G': n->unit = 1024 * 1024 * 1024; break;
        default: die("invalid -size unit in `%s'", s);
        }
    }
    if (*end != '\0')
        die("invalid argument `%s'", s);
}

static struct node *parse_or(void);

static struct node *parse_primary(void)
{
    const char *t;
    struct node *n;

    if (tpos >= ntoks)
        die("%s", "expected an expression");
    t = toks[tpos++];
    if (strcmp(t, "(") == 0) {
        n = parse_or();
        if (tpos >= ntoks || strcmp(toks[tpos], ")") != 0)
            die("%s", "missing `)'");
        tpos++;
        return n;
    }
    if (strcmp(t, "-name") == 0 || strcmp(t, "-iname") == 0) {
        n = mk(t[1] == 'i' ? N_INAME : N_NAME);
        n->arg = need_arg(t);
    } else if (strcmp(t, "-path") == 0 || strcmp(t, "-wholename") == 0 || strcmp(t, "-ipath") == 0) {
        n = mk(t[1] == 'i' ? N_IPATH : N_PATH);
        n->arg = need_arg(t);
    } else if (strcmp(t, "-type") == 0) {
        n = mk(N_TYPE);
        n->arg = need_arg(t);
        if (strlen(n->arg) != 1 || strchr("bcdfls p", n->arg[0]) == NULL || n->arg[0] == ' ')
            die("unknown argument to -type: %s", n->arg);
    } else if (strcmp(t, "-size") == 0) {
        n = mk(N_SIZE);
        parse_num(n, need_arg(t), 1);
    } else if (strcmp(t, "-mtime") == 0 || strcmp(t, "-mmin") == 0) {
        n = mk(t[2] == 't' ? N_MTIME : N_MMIN);
        parse_num(n, need_arg(t), 0);
    } else if (strcmp(t, "-links") == 0) {
        n = mk(N_LINKS);
        parse_num(n, need_arg(t), 0);
    } else if (strcmp(t, "-newer") == 0) {
        struct stat st;

        n = mk(N_NEWER);
        n->arg = need_arg(t);
        if (stat(n->arg, &st) != 0)
            die("%s: No such file or directory", n->arg);
        n->t = st.st_mtime;
    } else if (strcmp(t, "-perm") == 0) {
        const char *s;
        char *end;

        n = mk(N_PERM);
        s = need_arg(t);
        n->cmp = 0;
        if (*s == '-') {
            n->cmp = -1;
            s++;
        } else if (*s == '/' || *s == '+') {
            n->cmp = 1;
            s++;
        }
        n->num = strtol(s, &end, 8);
        if (*s == '\0' || *end != '\0')
            die("invalid mode `%s' (only octal modes are supported)", s);
    } else if (strcmp(t, "-user") == 0 || strcmp(t, "-group") == 0) {
        n = mk(t[1] == 'u' ? N_USER : N_GROUP);
        n->arg = need_arg(t);
        n->num = strcmp(n->arg, "root") == 0 ? 0 : atoll(n->arg);
    } else if (strcmp(t, "-nouser") == 0 || strcmp(t, "-nogroup") == 0) {
        n = mk(N_NOUSER);
    } else if (strcmp(t, "-empty") == 0) {
        n = mk(N_EMPTY);
    } else if (strcmp(t, "-prune") == 0) {
        n = mk(N_PRUNE);
    } else if (strcmp(t, "-true") == 0) {
        n = mk(N_TRUE);
    } else if (strcmp(t, "-false") == 0) {
        n = mk(N_FALSE);
    } else if (strcmp(t, "-print") == 0) {
        n = mk(N_PRINT);
        have_action = 1;
    } else if (strcmp(t, "-print0") == 0) {
        n = mk(N_PRINT0);
        have_action = 1;
    } else if (strcmp(t, "-delete") == 0) {
        n = mk(N_DELETE);
        have_action = 1;
        depth_first = 1;
    } else if (strcmp(t, "-quit") == 0) {
        n = mk(N_QUIT);
        have_action = 1;
    } else if (strcmp(t, "-exec") == 0 || strcmp(t, "-ok") == 0) {
        int start = tpos;

        n = mk(t[1] == 'e' ? N_EXEC : N_OK);
        have_action = 1;
        while (tpos < ntoks && strcmp(toks[tpos], ";") != 0 &&
               !(strcmp(toks[tpos], "+") == 0 && tpos > start && strcmp(toks[tpos - 1], "{}") == 0 &&
                 n->type == N_EXEC))
            tpos++;
        if (tpos >= ntoks)
            die("missing argument to `%s'", t);
        n->plus = strcmp(toks[tpos], "+") == 0;
        n->argc = tpos - start;
        if (n->argc == 0)
            die("missing argument to `%s'", t);
        n->argv = toks + start;
        tpos++;
    } else if (strcmp(t, "-depth") == 0) {
        depth_first = 1;
        n = mk(N_TRUE);
    } else if (strcmp(t, "-maxdepth") == 0 || strcmp(t, "-mindepth") == 0) {
        const char *a = need_arg(t);
        char *end;
        long v = strtol(a, &end, 10);

        if (*a == '\0' || *end != '\0' || v < 0)
            die("invalid argument `%s'", a);
        if (t[2] == 'a')
            maxdepth = (int) v;
        else
            mindepth = (int) v;
        n = mk(N_TRUE);
    } else if (strcmp(t, "-xdev") == 0 || strcmp(t, "-mount") == 0 || strcmp(t, "-follow") == 0) {
        if (t[1] == 'f')
            follow = 2;
        n = mk(N_TRUE);
    } else {
        die("unknown predicate `%s'", t);
    }
    return n;
}

static struct node *parse_not(void)
{
    if (tpos < ntoks && (strcmp(toks[tpos], "!") == 0 || strcmp(toks[tpos], "-not") == 0)) {
        struct node *n = mk(N_NOT);

        tpos++;
        n->l = parse_not();
        return n;
    }
    return parse_primary();
}

static struct node *parse_and(void)
{
    struct node *l = parse_not();

    while (tpos < ntoks) {
        const char *t = toks[tpos];
        struct node *n;

        if (strcmp(t, "-o") == 0 || strcmp(t, "-or") == 0 || strcmp(t, ")") == 0)
            break;
        if (strcmp(t, "-a") == 0 || strcmp(t, "-and") == 0)
            tpos++;
        n = mk(N_AND);
        n->l = l;
        n->r = parse_not();
        l = n;
    }
    return l;
}

static struct node *parse_or(void)
{
    struct node *l = parse_and();

    while (tpos < ntoks && (strcmp(toks[tpos], "-o") == 0 || strcmp(toks[tpos], "-or") == 0)) {
        struct node *n = mk(N_OR);

        tpos++;
        n->l = l;
        n->r = parse_and();
        l = n;
    }
    return l;
}

/* ---- actions ---- */

static int run(char **argv)
{
    pid_t pid;
    int st;

    fflush(stdout);
    pid = fork();
    if (pid < 0) {
        fprintf(stderr, "find: fork: %s\n", strerror(errno));
        status = 1;
        return 0;
    }
    if (pid == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "find: %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) {
        if (errno != EINTR)
            return 0;
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

/* Replaces every {} in s by path */
static char *subst(const char *s, const char *path)
{
    size_t n = 1, pl = strlen(path);
    char *r, *o;

    for (const char *p = s; *p; p++)
        n += (p[0] == '{' && p[1] == '}') ? pl : 1;
    r = o = xmalloc(n);
    while (*s) {
        if (s[0] == '{' && s[1] == '}') {
            memcpy(o, path, pl);
            o += pl;
            s += 2;
        } else {
            *o++ = *s++;
        }
    }
    *o = '\0';
    return r;
}

static void flush_batch(struct node *n)
{
    char **argv;

    if (n->nbatch == 0)
        return;
    argv = xmalloc((size_t) (n->argc - 1 + n->nbatch + 1) * sizeof(*argv));
    for (int i = 0; i < n->argc - 1; i++)
        argv[i] = n->argv[i];
    for (int i = 0; i < n->nbatch; i++)
        argv[n->argc - 1 + i] = n->batch[i];
    argv[n->argc - 1 + n->nbatch] = NULL;
    if (!run(argv))
        status = 1;
    for (int i = 0; i < n->nbatch; i++)
        free(n->batch[i]);
    free(argv);
    n->nbatch = 0;
    n->batch_bytes = 0;
}

static void flush_all(struct node *n)
{
    if (n == NULL)
        return;
    if (n->type == N_EXEC && n->plus)
        flush_batch(n);
    flush_all(n->l);
    flush_all(n->r);
}

static int do_exec(struct node *n)
{
    if (n->plus) {
        if (n->batch == NULL)
            n->batch = xmalloc(1024 * sizeof(*n->batch));
        if (n->nbatch >= 1024 || n->batch_bytes + strlen(cur_path) > 32768)
            flush_batch(n);
        n->batch[n->nbatch++] = strdup(cur_path);
        n->batch_bytes += strlen(cur_path) + 1;
        return 1;
    }
    {
        char **argv = xmalloc((size_t) (n->argc + 1) * sizeof(*argv));
        int r;

        for (int i = 0; i < n->argc; i++)
            argv[i] = subst(n->argv[i], cur_path);
        argv[n->argc] = NULL;
        if (n->type == N_OK) {
            char ans[64];

            fprintf(stderr, "< %s ... %s > ? ", argv[0], cur_path);
            fflush(stderr);
            if (fgets(ans, sizeof(ans), stdin) == NULL || (ans[0] != 'y' && ans[0] != 'Y')) {
                for (int i = 0; i < n->argc; i++)
                    free(argv[i]);
                free(argv);
                return 0;
            }
        }
        r = run(argv);
        for (int i = 0; i < n->argc; i++)
            free(argv[i]);
        free(argv);
        return r;
    }
}

static int is_empty(void)
{
    if (S_ISREG(cur_st.st_mode))
        return cur_st.st_size == 0;
    if (S_ISDIR(cur_st.st_mode)) {
        DIR *d = opendir(cur_path);
        struct dirent *de;
        int empty = 1;

        if (d == NULL)
            return 0;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0) {
                empty = 0;
                break;
            }
        }
        closedir(d);
        return empty;
    }
    return 0;
}

static int cmp_num(const struct node *n, long long v)
{
    if (n->cmp > 0)
        return v > n->num;
    if (n->cmp < 0)
        return v < n->num;
    return v == n->num;
}

static const char *base_name(const char *p, char *buf, size_t size)
{
    size_t len = strlen(p);
    const char *s;

    while (len > 1 && p[len - 1] == '/')
        len--;
    if (len >= size)
        len = size - 1;
    memcpy(buf, p, len);
    buf[len] = '\0';
    s = strrchr(buf, '/');
    return (s != NULL && s[1] != '\0') ? s + 1 : buf;
}

static int eval(struct node *n)
{
    char buf[PATH_MAX];

    switch (n->type) {
    case N_AND: return eval(n->l) && eval(n->r);
    case N_OR: return eval(n->l) || eval(n->r);
    case N_NOT: return !eval(n->l);
    case N_TRUE: return 1;
    case N_FALSE: return 0;
    case N_NAME: return fnmatch(n->arg, base_name(cur_path, buf, sizeof(buf)), 0) == 0;
    case N_INAME: return fnmatch(n->arg, base_name(cur_path, buf, sizeof(buf)), FNM_CASEFOLD) == 0;
    case N_PATH: return fnmatch(n->arg, cur_path, 0) == 0;
    case N_IPATH: return fnmatch(n->arg, cur_path, FNM_CASEFOLD) == 0;
    case N_TYPE:
        switch (n->arg[0]) {
        case 'f': return S_ISREG(cur_st.st_mode);
        case 'd': return S_ISDIR(cur_st.st_mode);
        case 'l': return S_ISLNK(cur_st.st_mode);
        case 'b': return S_ISBLK(cur_st.st_mode);
        case 'c': return S_ISCHR(cur_st.st_mode);
        case 'p': return S_ISFIFO(cur_st.st_mode);
        case 's': return S_ISSOCK(cur_st.st_mode);
        }
        return 0;
    case N_SIZE: {
        long long unit = n->unit ? n->unit : 512;
        long long v = (cur_st.st_size + unit - 1) / unit;

        return cmp_num(n, v);
    }
    case N_MTIME: return cmp_num(n, (long long) (now - cur_st.st_mtime) / 86400);
    case N_MMIN: return cmp_num(n, (long long) (now - cur_st.st_mtime + 59) / 60);
    case N_LINKS: return cmp_num(n, (long long) cur_st.st_nlink);
    case N_NEWER: return cur_st.st_mtime > n->t;
    case N_PERM: {
        long long m = cur_st.st_mode & 07777;

        if (n->cmp < 0)
            return (m & n->num) == n->num;
        if (n->cmp > 0)
            return n->num == 0 || (m & n->num) != 0;
        return m == n->num;
    }
    case N_USER: return (long long) cur_st.st_uid == n->num;
    case N_GROUP: return (long long) cur_st.st_gid == n->num;
    case N_NOUSER: return 0;
    case N_EMPTY: return is_empty();
    case N_PRUNE:
        pruned = 1;
        return 1;
    case N_PRINT:
        puts(cur_path);
        return 1;
    case N_PRINT0:
        fputs(cur_path, stdout);
        putchar('\0');
        return 1;
    case N_QUIT:
        quit = 1;
        return 1;
    case N_DELETE:
        if (strcmp(cur_path, ".") == 0)
            return 1;
        if ((S_ISDIR(cur_st.st_mode) ? rmdir(cur_path) : unlink(cur_path)) != 0) {
            fprintf(stderr, "find: cannot delete `%s': %s\n", cur_path, strerror(errno));
            status = 1;
            return 0;
        }
        return 1;
    case N_EXEC: case N_OK: return do_exec(n);
    }
    return 0;
}

static void visit(const char *path, const struct stat *st, int depth)
{
    if (quit || depth < mindepth)
        return;
    cur_path = path;
    cur_st = *st;
    cur_depth = depth;
    if (root != NULL) {
        if (eval(root) && !have_action)
            puts(path);
    } else {
        puts(path);
    }
}

static void walk(const char *path, int depth, int top)
{
    struct stat st;
    int rc;

    if (quit)
        return;
    if (follow == 2 || (follow == 1 && top))
        rc = stat(path, &st);
    else
        rc = lstat(path, &st);
    if (rc != 0 && follow && lstat(path, &st) == 0)
        rc = 0;     /* dangling symlink */
    if (rc != 0) {
        fprintf(stderr, "find: `%s': %s\n", path, strerror(errno));
        status = 1;
        return;
    }
    pruned = 0;
    if (!depth_first)
        visit(path, &st, depth);
    if (S_ISDIR(st.st_mode) && !pruned && (maxdepth < 0 || depth < maxdepth) && !quit) {
        DIR *d = opendir(path);
        struct dirent *de;

        if (d == NULL) {
            fprintf(stderr, "find: `%s': %s\n", path, strerror(errno));
            status = 1;
        } else {
            size_t plen = strlen(path);

            while ((de = readdir(d)) != NULL && !quit) {
                char *child;
                size_t n;

                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                    continue;
                n = plen + strlen(de->d_name) + 2;
                child = xmalloc(n);
                snprintf(child, n, "%s%s%s", path, plen && path[plen - 1] == '/' ? "" : "/", de->d_name);
                walk(child, depth + 1, 0);
                free(child);
            }
            closedir(d);
        }
    }
    if (depth_first)
        visit(path, &st, depth);
}

int main(int argc, char **argv)
{
    int i = 1, first_expr;

    now = time(NULL);
    for (; i < argc; i++) {
        if (strcmp(argv[i], "-H") == 0)
            follow = 1;
        else if (strcmp(argv[i], "-L") == 0)
            follow = 2;
        else if (strcmp(argv[i], "-P") == 0)
            follow = 0;
        else if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else
            break;
    }
    first_expr = i;
    while (first_expr < argc && argv[first_expr][0] != '-' && strcmp(argv[first_expr], "(") != 0 &&
           strcmp(argv[first_expr], "!") != 0)
        first_expr++;
    toks = argv + first_expr;
    ntoks = argc - first_expr;
    if (ntoks > 0) {
        root = parse_or();
        if (tpos < ntoks)
            die("unexpected `%s'", toks[tpos]);
    }
    if (first_expr == i) {
        walk(".", 0, 1);
    } else {
        for (int k = i; k < first_expr && !quit; k++)
            walk(argv[k], 0, 1);
    }
    flush_all(root);
    if (fflush(stdout) != 0)
        status = 1;
    return status;
}
