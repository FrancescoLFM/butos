/*
 * test expression / [ expression ]: evaluate a conditional expression.
 * Exit 0 when true, 1 when false, 2 on errors.
 *
 * POSIX rules for 0-4 arguments are applied first; longer expressions are
 * parsed with ! ( ) -a -o (XSI), -a binding tighter than -o.
 * Unary: -b -c -d -e -f -g -h -k -L -n -p -r -S -s -t -u -w -x -z -O -G
 * Binary: = != == < > -eq -ne -gt -ge -lt -le -nt -ot -ef
 */

#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char **av;
static int ac, pos;

static void syntax(const char *what, const char *arg) __attribute__((noreturn));
static void syntax(const char *what, const char *arg)
{
    if (arg)
        warnx("%s: %s", arg, what);
    else
        warnx("%s", what);
    exit(2);
}

static long long integer(const char *s)
{
    const char *p = s;
    char *end;
    long long v;

    while (isspace((unsigned char) *p))
        p++;
    errno = 0;
    v = strtoll(p, &end, 10);
    if (end == p)
        syntax("integer expression expected", s);
    while (isspace((unsigned char) *end))
        end++;
    if (*end != '\0')
        syntax("integer expression expected", s);
    if (errno == ERANGE)
        syntax("integer out of range", s);
    return v;
}

static int is_unary(const char *s)
{
    return s[0] == '-' && s[1] && !s[2] && strchr("bcdefghkLnprSstuwxzOG", s[1]);
}

static int is_binary(const char *s)
{
    static const char *const ops[] = {
        "=", "!=", "==", "<", ">", "-eq", "-ne", "-gt", "-ge", "-lt", "-le",
        "-nt", "-ot", "-ef", "-a", "-o", NULL
    };

    for (int i = 0; ops[i]; i++)
        if (strcmp(s, ops[i]) == 0)
            return 1;
    return 0;
}

static int unary(const char *op, const char *arg)
{
    struct stat st;

    switch (op[1]) {
    case 'n': return arg[0] != '\0';
    case 'z': return arg[0] == '\0';
    case 't': return isatty((int) integer(arg));
    case 'r': return access(arg, R_OK) == 0;
    case 'w': return access(arg, W_OK) == 0;
    case 'x': return access(arg, X_OK) == 0;
    case 'h': case 'L':
        return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
    }
    if (stat(arg, &st) < 0)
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
    case 'S': return S_ISSOCK(st.st_mode);
    case 's': return st.st_size > 0;
    case 'u': return (st.st_mode & S_ISUID) != 0;
    case 'O': return st.st_uid == geteuid();
    case 'G': return st.st_gid == getegid();
    }
    return 0;
}

static int binary(const char *a, const char *op, const char *b)
{
    struct stat sa, sb;

    if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0)
        return strcmp(a, b) == 0;
    if (strcmp(op, "!=") == 0)
        return strcmp(a, b) != 0;
    if (strcmp(op, "<") == 0)
        return strcmp(a, b) < 0;
    if (strcmp(op, ">") == 0)
        return strcmp(a, b) > 0;
    if (strcmp(op, "-a") == 0)
        return a[0] != '\0' && b[0] != '\0';
    if (strcmp(op, "-o") == 0)
        return a[0] != '\0' || b[0] != '\0';
    if (strcmp(op, "-nt") == 0 || strcmp(op, "-ot") == 0 || strcmp(op, "-ef") == 0) {
        int ea = stat(a, &sa) == 0, eb = stat(b, &sb) == 0;
        if (op[1] == 'e')
            return ea && eb && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
        if (op[1] == 'n')
            return ea && (!eb || sa.st_mtime > sb.st_mtime);
        return eb && (!ea || sa.st_mtime < sb.st_mtime);
    }
    {
        long long x = integer(a), y = integer(b);
        if (strcmp(op, "-eq") == 0) return x == y;
        if (strcmp(op, "-ne") == 0) return x != y;
        if (strcmp(op, "-gt") == 0) return x > y;
        if (strcmp(op, "-ge") == 0) return x >= y;
        if (strcmp(op, "-lt") == 0) return x < y;
        if (strcmp(op, "-le") == 0) return x <= y;
    }
    syntax("unknown binary operator", op);
}

/* ---- General parser (more than four arguments) ---- */

static int parse_or(void);

static const char *peek(int k)
{
    return pos + k < ac ? av[pos + k] : NULL;
}

static int parse_primary(void)
{
    const char *a = peek(0);

    if (a == NULL)
        syntax("argument expected", NULL);
    if (strcmp(a, "(") == 0) {
        int v;
        pos++;
        v = parse_or();
        if (peek(0) == NULL || strcmp(peek(0), ")") != 0)
            syntax("')' expected", NULL);
        pos++;
        return v;
    }
    /* A binary operator after the operand wins over a unary reading */
    if (peek(1) && peek(2) && is_binary(peek(1)) && strcmp(peek(1), "-a") && strcmp(peek(1), "-o")) {
        int v = binary(a, peek(1), peek(2));
        pos += 3;
        return v;
    }
    if (is_unary(a) && peek(1)) {
        int v = unary(a, peek(1));
        pos += 2;
        return v;
    }
    pos++;
    return a[0] != '\0';
}

static int parse_not(void)
{
    if (peek(0) && strcmp(peek(0), "!") == 0) {
        pos++;
        return !parse_not();
    }
    return parse_primary();
}

static int parse_and(void)
{
    int v = parse_not();

    while (peek(0) && strcmp(peek(0), "-a") == 0) {
        pos++;
        v = parse_not() && v;
    }
    return v;
}

static int parse_or(void)
{
    int v = parse_and();

    while (peek(0) && strcmp(peek(0), "-o") == 0) {
        pos++;
        v = parse_and() || v;
    }
    return v;
}

static int general(char **args, int n)
{
    int v;

    av = args;
    ac = n;
    pos = 0;
    v = parse_or();
    if (pos != ac)
        syntax("unexpected argument", av[pos]);
    return v;
}

/* ---- POSIX rules by argument count ---- */

static int eval(char **a, int n)
{
    switch (n) {
    case 0:
        return 0;
    case 1:
        return a[0][0] != '\0';
    case 2:
        if (strcmp(a[0], "!") == 0)
            return !eval(a + 1, 1);
        if (is_unary(a[0]))
            return unary(a[0], a[1]);
        syntax("unary operator expected", a[0]);
    case 3:
        if (is_binary(a[1]))
            return binary(a[0], a[1], a[2]);
        if (strcmp(a[0], "!") == 0)
            return !eval(a + 1, 2);
        if (strcmp(a[0], "(") == 0 && strcmp(a[2], ")") == 0)
            return eval(a + 1, 1);
        return general(a, n);
    case 4:
        if (strcmp(a[0], "!") == 0)
            return !eval(a + 1, 3);
        if (strcmp(a[0], "(") == 0 && strcmp(a[3], ")") == 0)
            return eval(a + 1, 2);
        return general(a, n);
    default:
        return general(a, n);
    }
}

int main(int argc, char *argv[])
{
    const char *name = strrchr(argv[0], '/');

    name = name ? name + 1 : argv[0];
    if (strcmp(name, "[") == 0) {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0)
            syntax("missing ']'", NULL);
        argc--;
    }
    return eval(argv + 1, argc - 1) ? 0 : 1;
}
