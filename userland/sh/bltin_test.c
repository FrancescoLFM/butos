/*
 * test / [: POSIX rules by argument count (0-4 arguments), a recursive
 * descent parser with ! -a -o ( ) beyond that.
 */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <ctype.h>
#include <inttypes.h>
#include <sys/stat.h>

struct tst {
    char **argv;
    int pos, argc;
    int err;
};

static void terr(struct tst *t, const char *msg, const char *arg)
{
    if (!t->err) {
        if (arg != NULL)
            sh_warn("test: %s: %s", arg, msg);
        else
            sh_warn("test: %s", msg);
    }
    t->err = 1;
}

static int is_unary(const char *s)
{
    return s[0] == '-' && s[1] != '\0' && s[2] == '\0' && strchr("bcdefghknprsStuwxzLOG", s[1]) != NULL;
}

static int is_binary(const char *s)
{
    static const char *const ops[] = {
        "=", "==", "!=", "<", ">", "-eq", "-ne", "-lt", "-le", "-gt", "-ge", "-nt", "-ot", "-ef", NULL,
    };

    for (int i = 0; ops[i] != NULL; i++)
        if (strcmp(s, ops[i]) == 0)
            return 1;
    return 0;
}

static int get_num(struct tst *t, const char *s, intmax_t *v)
{
    char *end;
    const char *p = s;

    while (isspace((unsigned char) *p))
        p++;
    errno = 0;
    *v = strtoimax(p, &end, 10);
    while (isspace((unsigned char) *end))
        end++;
    if (*p == '\0' || *end != '\0' || errno != 0) {
        terr(t, "integer expression expected", s);
        return -1;
    }
    return 0;
}

static int unary(struct tst *t, const char *op, const char *arg)
{
    struct stat st;
    int r;

    switch (op[1]) {
    case 'n':
        return arg[0] != '\0';
    case 'z':
        return arg[0] == '\0';
    case 't': {
        int fd;

        if (get_num(t, arg, &(intmax_t) { 0 }) < 0)
            return 0;
        fd = atoi(arg);
        return isatty(fd);
    }
    case 'h':
    case 'L':
        return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
    case 'r':
        return access(arg, R_OK) == 0;
    case 'w':
        return access(arg, W_OK) == 0;
    case 'x':
        return access(arg, X_OK) == 0;
    case 'O':
    case 'G':
        return stat(arg, &st) == 0;
    }
    r = stat(arg, &st);
    if (r < 0)
        return 0;
    switch (op[1]) {
    case 'b': return S_ISBLK(st.st_mode);
    case 'c': return S_ISCHR(st.st_mode);
    case 'd': return S_ISDIR(st.st_mode);
    case 'e': return 1;
    case 'f': return S_ISREG(st.st_mode);
    case 'g': return (st.st_mode & S_ISGID) != 0;
    case 'k': return (st.st_mode & S_ISVTX) != 0;
    case 'p': return S_ISFIFO(st.st_mode);
    case 's': return st.st_size > 0;
    case 'S': return S_ISSOCK(st.st_mode);
    case 'u': return (st.st_mode & S_ISUID) != 0;
    }
    return 0;
}

static int binary(struct tst *t, const char *a, const char *op, const char *b)
{
    intmax_t x, y;
    struct stat sa, sb;

    if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0)
        return strcmp(a, b) == 0;
    if (strcmp(op, "!=") == 0)
        return strcmp(a, b) != 0;
    if (strcmp(op, "<") == 0)
        return strcmp(a, b) < 0;
    if (strcmp(op, ">") == 0)
        return strcmp(a, b) > 0;
    if (op[1] == 'n' && op[2] == 't')
        return stat(a, &sa) == 0 && (stat(b, &sb) != 0 || sa.st_mtime > sb.st_mtime);
    if (op[1] == 'o' && op[2] == 't')
        return stat(b, &sb) == 0 && (stat(a, &sa) != 0 || sa.st_mtime < sb.st_mtime);
    if (op[1] == 'e' && op[2] == 'f')
        return stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
    if (get_num(t, a, &x) < 0 || get_num(t, b, &y) < 0)
        return 0;
    if (strcmp(op, "-eq") == 0) return x == y;
    if (strcmp(op, "-ne") == 0) return x != y;
    if (strcmp(op, "-lt") == 0) return x < y;
    if (strcmp(op, "-le") == 0) return x <= y;
    if (strcmp(op, "-gt") == 0) return x > y;
    if (strcmp(op, "-ge") == 0) return x >= y;
    return 0;
}

static const char *cur(struct tst *t)
{
    return t->pos < t->argc ? t->argv[t->pos] : NULL;
}

static int t_or(struct tst *t);

static int t_primary(struct tst *t)
{
    const char *a = cur(t);

    if (a == NULL) {
        terr(t, "argument expected", NULL);
        return 0;
    }
    if (strcmp(a, "(") == 0) {
        int r;

        t->pos++;
        r = t_or(t);
        if (cur(t) == NULL || strcmp(cur(t), ")") != 0) {
            terr(t, "')' expected", NULL);
            return 0;
        }
        t->pos++;
        return r;
    }
    /* binary first: "a = b", even if a looks like an operator */
    if (t->pos + 2 < t->argc && is_binary(t->argv[t->pos + 1])) {
        int r = binary(t, a, t->argv[t->pos + 1], t->argv[t->pos + 2]);

        t->pos += 3;
        return r;
    }
    if (is_unary(a) && t->pos + 1 < t->argc) {
        int r = unary(t, a, t->argv[t->pos + 1]);

        t->pos += 2;
        return r;
    }
    t->pos++;
    return a[0] != '\0';
}

static int t_not(struct tst *t)
{
    if (cur(t) != NULL && strcmp(cur(t), "!") == 0 && t->pos + 1 < t->argc) {
        t->pos++;
        return !t_not(t);
    }
    return t_primary(t);
}

static int t_and(struct tst *t)
{
    int r = t_not(t);

    while (cur(t) != NULL && strcmp(cur(t), "-a") == 0) {
        int r2;

        t->pos++;
        r2 = t_not(t);
        r = r && r2;
    }
    return r;
}

static int t_or(struct tst *t)
{
    int r = t_and(t);

    while (cur(t) != NULL && strcmp(cur(t), "-o") == 0) {
        int r2;

        t->pos++;
        r2 = t_and(t);
        r = r || r2;
    }
    return r;
}

/* POSIX rules for 0..4 arguments; -1: use the general parser */
static int test_counted(struct tst *t, char **a, int n)
{
    switch (n) {
    case 0:
        return 0;
    case 1:
        return a[0][0] != '\0';
    case 2:
        if (strcmp(a[0], "!") == 0)
            return a[1][0] == '\0';
        if (is_unary(a[0]))
            return unary(t, a[0], a[1]);
        terr(t, "unary operator expected", a[0]);
        return 0;
    case 3:
        if (is_binary(a[1]))
            return binary(t, a[0], a[1], a[2]);
        if (strcmp(a[1], "-a") == 0)
            return a[0][0] != '\0' && a[2][0] != '\0';
        if (strcmp(a[1], "-o") == 0)
            return a[0][0] != '\0' || a[2][0] != '\0';
        if (strcmp(a[0], "!") == 0)
            return !test_counted(t, a + 1, 2);
        if (strcmp(a[0], "(") == 0 && strcmp(a[2], ")") == 0)
            return a[1][0] != '\0';
        return -1;
    case 4:
        if (strcmp(a[0], "!") == 0)
            return !test_counted(t, a + 1, 3);
        if (strcmp(a[0], "(") == 0 && strcmp(a[3], ")") == 0)
            return test_counted(t, a + 1, 2);
        return -1;
    }
    return -1;
}

int bltin_test(int argc, char **argv)
{
    struct tst t;
    int r;

    if (strcmp(argv[0], "[") == 0) {
        if (strcmp(argv[argc - 1], "]") != 0) {
            sh_warn("[: missing ']'");
            return 2;
        }
        argc--;
    }
    t.argv = argv + 1;
    t.argc = argc - 1;
    t.pos = 0;
    t.err = 0;
    r = test_counted(&t, t.argv, t.argc);
    if (r < 0) {
        r = t_or(&t);
        if (!t.err && t.pos < t.argc)
            terr(&t, "unexpected argument", t.argv[t.pos]);
    }
    if (t.err)
        return 2;
    return r ? 0 : 1;
}
