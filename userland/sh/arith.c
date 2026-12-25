/*
 * Arithmetic expansion $((...)): signed intmax_t, C operators and
 * precedence, variables (unset or empty = 0, values evaluated recursively),
 * assignments (= += -= *= /= %= <<= >>= &= ^= |=), ++/--, ?:, comma.
 */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>

struct ar {
    const char *s;
    int noeval;
    int err;
    int depth;
};

static intmax_t ar_comma(struct ar *a);
static intmax_t ar_assign(struct ar *a);
static intmax_t ar_unary(struct ar *a);
static int arith_eval_depth(const char *expr, intmax_t *result, int depth);

static void ar_error(struct ar *a, const char *msg)
{
    if (!a->err)
        sh_warn("arithmetic: %s", msg);
    a->err = 1;
}

static void skipws(struct ar *a)
{
    while (*a->s == ' ' || *a->s == '\t' || *a->s == '\n')
        a->s++;
}

static intmax_t var_value(struct ar *a, const char *name)
{
    const char *v = getvar(name);
    intmax_t r = 0;
    char *end;

    if (v == NULL || *v == '\0') {
        if (opt.nounset && v == NULL && !a->noeval) {
            sh_warn("%s: parameter not set", name);
            a->err = 1;
        }
        return 0;
    }
    while (*v == ' ' || *v == '\t')
        v++;
    r = strtoimax(v, &end, 0);
    while (*end == ' ' || *end == '\t')
        end++;
    if (*end == '\0' && end != v)
        return r;
    if (a->depth > 16) {
        ar_error(a, "expression recursion too deep");
        return 0;
    }
    if (arith_eval_depth(v, &r, a->depth + 1) < 0)
        a->err = 1;
    return r;
}

static void set_value(struct ar *a, const char *name, intmax_t v)
{
    if (a->noeval)
        return;
    if (setvar_int(name, v) < 0) {
        sh_warn("%s: is read only", name);
        a->err = 1;
    }
}

static int read_name(struct ar *a, char *buf, size_t size)
{
    size_t n = 0;

    if (!is_name_start((unsigned char) *a->s))
        return 0;
    while (is_name_char((unsigned char) *a->s)) {
        if (n + 1 < size)
            buf[n++] = *a->s;
        a->s++;
    }
    buf[n] = '\0';
    return 1;
}

static intmax_t ar_primary(struct ar *a)
{
    char name[128];
    intmax_t v;

    skipws(a);
    if (*a->s == '(') {
        a->s++;
        v = ar_comma(a);
        skipws(a);
        if (*a->s != ')')
            ar_error(a, "missing ')'");
        else
            a->s++;
        return v;
    }
    if (isdigit((unsigned char) *a->s)) {
        char *end;

        v = strtoimax(a->s, &end, 0);
        if (*end == '#') {
            /* base#number */
            int base = (int) v;
            const char *p = end + 1;

            v = 0;
            if (base < 2 || base > 64) {
                ar_error(a, "invalid base");
                return 0;
            }
            for (;; p++) {
                int d;

                if (isdigit((unsigned char) *p))
                    d = *p - '0';
                else if (*p >= 'a' && *p <= 'z')
                    d = *p - 'a' + 10;
                else if (*p >= 'A' && *p <= 'Z')
                    d = *p - 'A' + (base <= 36 ? 10 : 36);
                else if (*p == '@')
                    d = 62;
                else if (*p == '_')
                    d = 63;
                else
                    break;
                if (d >= base) {
                    ar_error(a, "value too great for base");
                    return 0;
                }
                v = v * base + d;
            }
            end = (char *) p;
        }
        if (is_name_char((unsigned char) *end)) {
            ar_error(a, "invalid number");
            return 0;
        }
        a->s = end;
        return v;
    }
    if (read_name(a, name, sizeof(name))) {
        v = var_value(a, name);
        skipws(a);
        if ((a->s[0] == '+' && a->s[1] == '+') || (a->s[0] == '-' && a->s[1] == '-')) {
            set_value(a, name, a->s[0] == '+' ? v + 1 : v - 1);
            a->s += 2;
        }
        return v;
    }
    if (*a->s == '\0')
        ar_error(a, "syntax error: operand expected");
    else
        ar_error(a, "syntax error: invalid operand");
    return 0;
}

static intmax_t ar_unary(struct ar *a)
{
    skipws(a);
    if ((a->s[0] == '+' && a->s[1] == '+') || (a->s[0] == '-' && a->s[1] == '-')) {
        const char *save = a->s;
        char name[128];
        int inc = a->s[0] == '+';

        a->s += 2;
        skipws(a);
        if (read_name(a, name, sizeof(name))) {
            intmax_t v = var_value(a, name) + (inc ? 1 : -1);

            set_value(a, name, v);
            return v;
        }
        a->s = save + 1;
        return inc ? ar_unary(a) : -ar_unary(a);
    }
    switch (*a->s) {
    case '+':
        a->s++;
        return ar_unary(a);
    case '-':
        a->s++;
        return -ar_unary(a);
    case '!':
        a->s++;
        return !ar_unary(a);
    case '~':
        a->s++;
        return ~ar_unary(a);
    }
    return ar_primary(a);
}

/* Binary operators: returns precedence (0 = none) and the length */
enum { OP_MUL = 1, OP_DIV, OP_MOD, OP_ADD, OP_SUB, OP_SHL, OP_SHR, OP_LT, OP_LE, OP_GT, OP_GE,
       OP_EQ, OP_NE, OP_BAND, OP_XOR, OP_BOR, OP_LAND, OP_LOR };

static int peek_binop(struct ar *a, int *op, int *len)
{
    const char *s;

    skipws(a);
    s = a->s;
    *len = 1;
    switch (s[0]) {
    case '*':
        if (s[1] == '=')
            return 0;
        *op = OP_MUL;
        return 10;
    case '/':
        if (s[1] == '=')
            return 0;
        *op = OP_DIV;
        return 10;
    case '%':
        if (s[1] == '=')
            return 0;
        *op = OP_MOD;
        return 10;
    case '+':
        if (s[1] == '=' || s[1] == '+')
            return 0;
        *op = OP_ADD;
        return 9;
    case '-':
        if (s[1] == '=' || s[1] == '-')
            return 0;
        *op = OP_SUB;
        return 9;
    case '<':
        if (s[1] == '<') {
            if (s[2] == '=')
                return 0;
            *op = OP_SHL;
            *len = 2;
            return 8;
        }
        if (s[1] == '=') {
            *op = OP_LE;
            *len = 2;
            return 7;
        }
        *op = OP_LT;
        return 7;
    case '>':
        if (s[1] == '>') {
            if (s[2] == '=')
                return 0;
            *op = OP_SHR;
            *len = 2;
            return 8;
        }
        if (s[1] == '=') {
            *op = OP_GE;
            *len = 2;
            return 7;
        }
        *op = OP_GT;
        return 7;
    case '=':
        if (s[1] == '=') {
            *op = OP_EQ;
            *len = 2;
            return 6;
        }
        return 0;
    case '!':
        if (s[1] == '=') {
            *op = OP_NE;
            *len = 2;
            return 6;
        }
        return 0;
    case '&':
        if (s[1] == '&') {
            *op = OP_LAND;
            *len = 2;
            return 2;
        }
        if (s[1] == '=')
            return 0;
        *op = OP_BAND;
        return 5;
    case '^':
        if (s[1] == '=')
            return 0;
        *op = OP_XOR;
        return 4;
    case '|':
        if (s[1] == '|') {
            *op = OP_LOR;
            *len = 2;
            return 1;
        }
        if (s[1] == '=')
            return 0;
        *op = OP_BOR;
        return 3;
    }
    return 0;
}

static intmax_t apply(struct ar *a, int op, intmax_t l, intmax_t r)
{
    switch (op) {
    case OP_MUL: return (intmax_t) ((uintmax_t) l * (uintmax_t) r);
    case OP_DIV:
    case OP_MOD:
        if (r == 0) {
            if (!a->noeval)
                ar_error(a, "division by zero");
            return 0;
        }
        if (r == -1)
            return op == OP_DIV ? (intmax_t) (0 - (uintmax_t) l) : 0;
        return op == OP_DIV ? l / r : l % r;
    case OP_ADD: return (intmax_t) ((uintmax_t) l + (uintmax_t) r);
    case OP_SUB: return (intmax_t) ((uintmax_t) l - (uintmax_t) r);
    case OP_SHL: return (intmax_t) ((uintmax_t) l << (r & 63));
    case OP_SHR: return l >> (r & 63);
    case OP_LT: return l < r;
    case OP_LE: return l <= r;
    case OP_GT: return l > r;
    case OP_GE: return l >= r;
    case OP_EQ: return l == r;
    case OP_NE: return l != r;
    case OP_BAND: return l & r;
    case OP_XOR: return l ^ r;
    case OP_BOR: return l | r;
    }
    return 0;
}

static intmax_t ar_binary(struct ar *a, int minprec)
{
    intmax_t l = ar_unary(a);

    for (;;) {
        int op, len, prec = peek_binop(a, &op, &len);
        intmax_t r;

        if (prec == 0 || prec < minprec || a->err)
            return l;
        a->s += len;
        if (op == OP_LAND || op == OP_LOR) {
            int skip = op == OP_LAND ? !l : !!l;

            a->noeval += skip;
            r = ar_binary(a, prec + 1);
            a->noeval -= skip;
            l = op == OP_LAND ? (l && r) : (l || r);
        } else {
            r = ar_binary(a, prec + 1);
            l = apply(a, op, l, r);
        }
    }
}

static intmax_t ar_ternary(struct ar *a)
{
    intmax_t c = ar_binary(a, 1), v1, v2;

    skipws(a);
    if (*a->s != '?')
        return c;
    a->s++;
    a->noeval += !c;
    v1 = ar_comma(a);
    a->noeval -= !c;
    skipws(a);
    if (*a->s != ':') {
        ar_error(a, "expected ':'");
        return 0;
    }
    a->s++;
    a->noeval += !!c;
    v2 = ar_ternary(a);
    a->noeval -= !!c;
    return c ? v1 : v2;
}

static intmax_t ar_assign(struct ar *a)
{
    const char *save;
    char name[128];

    skipws(a);
    save = a->s;
    if (read_name(a, name, sizeof(name))) {
        static const struct { const char *op; int code; } ops[] = {
            { "<<=", OP_SHL }, { ">>=", OP_SHR }, { "+=", OP_ADD }, { "-=", OP_SUB },
            { "*=", OP_MUL }, { "/=", OP_DIV }, { "%=", OP_MOD }, { "&=", OP_BAND },
            { "^=", OP_XOR }, { "|=", OP_BOR }, { "=", 0 },
        };

        skipws(a);
        for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
            size_t n = strlen(ops[i].op);

            if (strncmp(a->s, ops[i].op, n) == 0 && !(n == 1 && a->s[1] == '=')) {
                intmax_t r, v;

                a->s += n;
                r = ar_assign(a);
                v = ops[i].code ? apply(a, ops[i].code, var_value(a, name), r) : r;
                set_value(a, name, v);
                return v;
            }
        }
        a->s = save;
    }
    return ar_ternary(a);
}

static intmax_t ar_comma(struct ar *a)
{
    intmax_t v = ar_assign(a);

    skipws(a);
    while (*a->s == ',' && !a->err) {
        a->s++;
        v = ar_assign(a);
        skipws(a);
    }
    return v;
}

static int arith_eval_depth(const char *expr, intmax_t *result, int depth)
{
    struct ar a = { expr, 0, 0, depth };
    intmax_t v;

    skipws(&a);
    if (*a.s == '\0') {
        *result = 0;
        return 0;
    }
    v = ar_comma(&a);
    skipws(&a);
    if (!a.err && *a.s != '\0')
        ar_error(&a, "syntax error in expression");
    if (a.err)
        return -1;
    *result = v;
    return 0;
}

int arith_eval(const char *expr, intmax_t *result)
{
    return arith_eval_depth(expr, result, 0);
}
