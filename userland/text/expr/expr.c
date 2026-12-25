/*
 * expr - evaluate an expression (POSIX, plus the GNU match, substr,
 * index, length and + keywords).
 *
 * Grammar, lowest precedence first:
 *   or:   and { | and }        and:  cmp { & cmp }
 *   cmp:  add { (= != < <= > >=) add }
 *   add:  mul { (+ -) mul }    mul:  match { (* / %) match }
 *   match: prim { : prim }     prim: ( or ) | keyword ... | string
 * Integers are decimal with an optional sign (64-bit, overflow is an
 * error). Exit status: 0 result neither null nor 0, 1 null or 0,
 * 2 invalid expression, 3 other error.
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct val {
    char *s;            /* string form (always set) */
    long long n;
    int is_num;
};

static char **tok;
static int ntok, pos;

static void syntax(void)
{
    fprintf(stderr, "expr: syntax error\n");
    exit(2);
}

static void fail(const char *msg)
{
    fprintf(stderr, "expr: %s\n", msg);
    exit(2);
}

static char *xstrdup(const char *s)
{
    char *p = strdup(s);

    if (p == NULL) {
        fprintf(stderr, "expr: out of memory\n");
        exit(3);
    }
    return p;
}

static int parse_int(const char *s, long long *out)
{
    const char *p = s;
    long long v = 0;
    int neg = 0;

    if (*p == '-' || *p == '+') {
        neg = *p == '-';
        p++;
    }
    if (!isdigit((unsigned char) *p))
        return 0;
    for (; *p; p++) {
        int d;

        if (!isdigit((unsigned char) *p))
            return 0;
        d = *p - '0';
        if (v > (LLONG_MAX - d) / 10) {
            if (neg && v == (LLONG_MAX - d + 1) / 10 && p[1] == '\0') {
                *out = LLONG_MIN;
                return 1;
            }
            fail("integer is too large");
        }
        v = v * 10 + d;
    }
    *out = neg ? -v : v;
    return 1;
}

static struct val mkstr(const char *s)
{
    struct val v;

    v.s = xstrdup(s);
    v.is_num = parse_int(s, &v.n);
    return v;
}

static struct val mknum(long long n)
{
    struct val v;
    char buf[32];

    snprintf(buf, sizeof(buf), "%lld", n);
    v.s = xstrdup(buf);
    v.n = n;
    v.is_num = 1;
    return v;
}

static int is_null(const struct val *v)
{
    return v->s[0] == '\0' || (v->is_num && v->n == 0);
}

static long long need_num(const struct val *v)
{
    if (!v->is_num)
        fail("non-integer argument");
    return v->n;
}

static int peek_is(const char *s)
{
    return pos < ntok && strcmp(tok[pos], s) == 0;
}

static struct val parse_or(void);

/* string : regex, anchored at the start (BRE) */
static struct val do_match(const struct val *str, const struct val *re)
{
    regex_t r;
    regmatch_t m[2];
    char *pat;
    size_t n = strlen(re->s);
    int rc;

    pat = malloc(n + 2);
    if (pat == NULL)
        exit(3);
    pat[0] = '^';
    memcpy(pat + 1, re->s, n + 1);
    rc = regcomp(&r, re->s[0] == '^' ? re->s : pat, 0);
    free(pat);
    if (rc != 0) {
        char msg[128];

        regerror(rc, &r, msg, sizeof(msg));
        fprintf(stderr, "expr: %s\n", msg);
        exit(2);
    }
    if (regexec(&r, str->s, 2, m, 0) == 0) {
        if (r.re_nsub > 0) {
            struct val v;

            if (m[1].rm_so < 0)
                v = mkstr("");
            else {
                char *t = strndup(str->s + m[1].rm_so, (size_t) (m[1].rm_eo - m[1].rm_so));

                v = mkstr(t);
                free(t);
            }
            regfree(&r);
            return v;
        }
        regfree(&r);
        return mknum((long long) m[0].rm_eo);
    }
    {
        int sub = r.re_nsub > 0;

        regfree(&r);
        return sub ? mkstr("") : mknum(0);
    }
}

static struct val parse_prim(void)
{
    const char *t;

    if (pos >= ntok)
        syntax();
    t = tok[pos++];
    if (strcmp(t, "(") == 0) {
        struct val v = parse_or();

        if (!peek_is(")"))
            syntax();
        pos++;
        return v;
    }
    if (strcmp(t, "+") == 0 && pos < ntok) {
        return mkstr(tok[pos++]);
    }
    if (strcmp(t, "length") == 0 && pos < ntok) {
        struct val a = parse_prim();

        return mknum((long long) strlen(a.s));
    }
    if (strcmp(t, "match") == 0 && pos + 1 < ntok) {
        struct val a = parse_prim(), b = parse_prim();

        return do_match(&a, &b);
    }
    if (strcmp(t, "index") == 0 && pos + 1 < ntok) {
        struct val a = parse_prim(), b = parse_prim();
        size_t i = strcspn(a.s, b.s);

        return mknum(a.s[i] ? (long long) i + 1 : 0);
    }
    if (strcmp(t, "substr") == 0 && pos + 2 < ntok) {
        struct val a = parse_prim(), b = parse_prim(), c = parse_prim();
        long long len = (long long) strlen(a.s), p, n;
        char *r;
        struct val v;

        if (!b.is_num || !c.is_num || b.n < 1 || c.n < 1 || b.n > len)
            return mkstr("");
        p = b.n - 1;
        n = c.n > len - p ? len - p : c.n;
        r = strndup(a.s + p, (size_t) n);
        v = mkstr(r);
        free(r);
        return v;
    }
    if (strcmp(t, ")") == 0)
        syntax();
    return mkstr(t);
}

static struct val parse_match(void)
{
    struct val l = parse_prim();

    while (peek_is(":")) {
        struct val r;

        pos++;
        r = parse_prim();
        l = do_match(&l, &r);
    }
    return l;
}

static struct val parse_mul(void)
{
    struct val l = parse_match();

    while (peek_is("*") || peek_is("/") || peek_is("%")) {
        char op = tok[pos++][0];
        struct val r = parse_match();
        long long a = need_num(&l), b = need_num(&r), x;

        if (op == '*') {
            if (__builtin_mul_overflow(a, b, &x))
                fail("integer overflow");
        } else {
            if (b == 0)
                fail("division by zero");
            if (a == LLONG_MIN && b == -1)
                fail("integer overflow");
            x = op == '/' ? a / b : a % b;
        }
        l = mknum(x);
    }
    return l;
}

static struct val parse_add(void)
{
    struct val l = parse_mul();

    while (peek_is("+") || peek_is("-")) {
        char op = tok[pos++][0];
        struct val r = parse_mul();
        long long a = need_num(&l), b = need_num(&r), x;

        if (op == '+' ? __builtin_add_overflow(a, b, &x) : __builtin_sub_overflow(a, b, &x))
            fail("integer overflow");
        l = mknum(x);
    }
    return l;
}

static struct val parse_cmp(void)
{
    static const char *const ops[] = { "=", "!=", "<", "<=", ">", ">=", "==", NULL };
    struct val l = parse_add();

    for (;;) {
        int op = -1, c;
        struct val r;

        for (int i = 0; ops[i] && pos < ntok; i++)
            if (strcmp(tok[pos], ops[i]) == 0)
                op = i;
        if (op < 0)
            return l;
        pos++;
        r = parse_add();
        if (l.is_num && r.is_num)
            c = l.n < r.n ? -1 : l.n > r.n;
        else
            c = strcoll(l.s, r.s);
        switch (op) {
        case 0: case 6: c = c == 0; break;
        case 1: c = c != 0; break;
        case 2: c = c < 0; break;
        case 3: c = c <= 0; break;
        case 4: c = c > 0; break;
        default: c = c >= 0; break;
        }
        l = mknum(c);
    }
}

static struct val parse_and(void)
{
    struct val l = parse_cmp();

    while (peek_is("&")) {
        struct val r;

        pos++;
        r = parse_cmp();
        if (is_null(&l) || is_null(&r))
            l = mknum(0);
    }
    return l;
}

static struct val parse_or(void)
{
    struct val l = parse_and();

    while (peek_is("|")) {
        struct val r;

        pos++;
        r = parse_and();
        if (is_null(&l))
            l = is_null(&r) ? mknum(0) : r;
    }
    return l;
}

int main(int argc, char **argv)
{
    struct val v;

    tok = argv + 1;
    ntok = argc - 1;
    if (ntok > 0 && strcmp(tok[0], "--") == 0) {
        tok++;
        ntok--;
    }
    if (ntok == 0) {
        fprintf(stderr, "expr: missing operand\n");
        return 2;
    }
    v = parse_or();
    if (pos != ntok)
        syntax();
    puts(v.s);
    if (fflush(stdout) != 0)
        return 3;
    return is_null(&v);
}
