/*
 * Word expansion (POSIX 2.6): tilde, parameters, command substitution,
 * arithmetic, field splitting, pathname expansion, quote removal.
 *
 * A word is expanded into a buffer of characters with a flag each:
 *   XQ     quoted (no splitting, no globbing)
 *   XSPL   produced by an unquoted expansion (subject to field splitting)
 *   0      unquoted literal (globbing only)
 * plus zero-width markers: XBRK (field break of "$@"), XSBRK (break between
 * unquoted $@ / $* parameters), XEMP (a quoted empty string: the field
 * exists even if empty).
 */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <glob.h>
#include <fnmatch.h>
#include <pwd.h>
#include <sys/wait.h>
#include <ctype.h>

#define XQ      0x01
#define XSPL    0x02
#define XBRK    0x04
#define XSBRK   0x08
#define XEMP    0x10
#define XMARK   (XBRK | XSBRK | XEMP)

#define CX_DQ       0x01
#define CX_HEREDOC  0x02
#define CX_ASSIGN   0x04
#define CX_NOTILDE  0x08

struct xbuf {
    char *c;
    unsigned char *f;
    size_t len, cap;
};

int cmdsubst_status = -1;

static void xb_init(struct xbuf *x)
{
    memset(x, 0, sizeof(*x));
}

static void xb_free(struct xbuf *x)
{
    free(x->c);
    free(x->f);
    xb_init(x);
}

static void xb_add(struct xbuf *x, int c, int flag)
{
    if (x->len + 1 >= x->cap) {
        x->cap = x->cap ? x->cap * 2 : 64;
        x->c = xrealloc(x->c, x->cap);
        x->f = xrealloc(x->f, x->cap);
    }
    x->c[x->len] = (char) c;
    x->f[x->len] = (unsigned char) flag;
    x->len++;
}

static void xb_addv(struct xbuf *x, const char *s, int dq)
{
    for (; *s; s++)
        xb_add(x, (unsigned char) *s, dq ? XQ : XSPL);
}

static char *xb_string(struct xbuf *x)
{
    struct str s;

    str_init(&s);
    for (size_t i = 0; i < x->len; i++) {
        if (x->f[i] & XBRK)
            str_addc(&s, ' ');
        else if (!(x->f[i] & XMARK))
            str_addc(&s, x->c[i]);
    }
    str_cstr(&s);
    return str_release(&s);
}

/* Pattern text: quoted special characters escaped with a backslash */
static char *xb_pattern(struct xbuf *x, size_t from, size_t to)
{
    struct str s;

    str_init(&s);
    for (size_t i = from; i < to; i++) {
        char c = x->c[i];

        if (x->f[i] & XMARK)
            continue;
        if (((x->f[i] & XQ) && strchr("*?[]\\", c) != NULL) || ((x->f[i] & XSPL) && c == '\\'))
            str_addc(&s, '\\');
        str_addc(&s, c);
    }
    str_cstr(&s);
    return str_release(&s);
}

static void expand_part(struct xbuf *xb, const char *s, size_t len, int ctx);

static char *expand_sub_string(const char *s, size_t len, int ctx)
{
    struct xbuf x;
    char *r;

    xb_init(&x);
    expand_part(&x, s, len, ctx);
    r = xb_string(&x);
    xb_free(&x);
    return r;
}

static char *expand_sub_pattern(const char *s, size_t len)
{
    struct xbuf x;
    char *r;

    xb_init(&x);
    expand_part(&x, s, len, CX_NOTILDE);
    r = xb_pattern(&x, 0, x.len);
    xb_free(&x);
    return r;
}

/* ------------------------------------------------------------------ scanning helpers */

static size_t skip_squote(const char *s, size_t len, size_t i)
{
    for (i++; i < len && s[i] != '\''; i++)
        ;
    return i + 1;
}

static size_t skip_bquote(const char *s, size_t len, size_t i)
{
    for (i++; i < len && s[i] != '`'; i++)
        if (s[i] == '\\')
            i++;
    return i + 1;
}

static size_t skip_dollar(const char *s, size_t len, size_t i);

static size_t skip_dquote(const char *s, size_t len, size_t i)
{
    for (i++; i < len && s[i] != '"';) {
        if (s[i] == '\\')
            i += 2;
        else if (s[i] == '`')
            i = skip_bquote(s, len, i);
        else if (s[i] == '$')
            i = skip_dollar(s, len, i);
        else
            i++;
    }
    return i + 1;
}

/* Index of the character closing a construct (close = '}' or ')'),
   skipping nested quoting and substitutions */
static size_t skip_to(const char *s, size_t len, size_t i, char close)
{
    int depth = 0;

    while (i < len) {
        char c = s[i];

        if (c == '\\') {
            i += 2;
        } else if (c == '\'') {
            i = skip_squote(s, len, i);
        } else if (c == '"') {
            i = skip_dquote(s, len, i);
        } else if (c == '`') {
            i = skip_bquote(s, len, i);
        } else if (c == '$' && i + 1 < len && s[i + 1] == '\'') {
            for (i += 2; i < len && s[i] != '\''; i++)
                if (s[i] == '\\')
                    i++;
            i++;
        } else if (c == '$') {
            i = skip_dollar(s, len, i);
        } else if (close == ')' && c == '(') {
            depth++;
            i++;
        } else if (c == close) {
            if (depth == 0)
                return i;
            depth--;
            i++;
        } else {
            i++;
        }
    }
    return len;
}

/* s[i] == '$': index after the whole $... construct */
static size_t skip_dollar(const char *s, size_t len, size_t i)
{
    if (i + 1 >= len)
        return i + 1;

    if (s[i + 1] == '{')
        return skip_to(s, len, i + 2, '}') + 1;
    if (s[i + 1] == '(') {
        if (i + 2 < len && s[i + 2] == '(')
            return skip_to(s, len, i + 3, ')') + 2;
        return skip_to(s, len, i + 2, ')') + 1;
    }
    return i + 1;
}

/* ------------------------------------------------------------------ parameters */

static const char *ifs_value(void)
{
    const char *ifs = getvar("IFS");

    return ifs != NULL ? ifs : " \t\n";
}

/* Value of a parameter (malloc'd) or NULL if unset. @ and * are joined. */
static char *param_value(const char *name)
{
    char buf[32];

    if (name[0] != '\0' && name[1] == '\0') {
        switch (name[0]) {
        case '?':
            snprintf(buf, sizeof(buf), "%d", laststatus);
            return xstrdup(buf);
        case '$':
            snprintf(buf, sizeof(buf), "%d", (int) rootpid);
            return xstrdup(buf);
        case '!':
            if (lastbgpid == 0)
                return NULL;
            snprintf(buf, sizeof(buf), "%d", (int) lastbgpid);
            return xstrdup(buf);
        case '#':
            snprintf(buf, sizeof(buf), "%d", posparams.argc);
            return xstrdup(buf);
        case '-':
            return opt_flags_string();
        case '@':
        case '*': {
            struct str s;
            const char *ifs = ifs_value();

            if (posparams.argc == 0)
                return NULL;
            str_init(&s);
            for (int i = 0; i < posparams.argc; i++) {
                if (i > 0 && (name[0] == '@' || ifs[0] != '\0'))
                    str_addc(&s, name[0] == '@' ? ' ' : ifs[0]);
                str_adds(&s, posparams.argv[i]);
            }
            str_cstr(&s);
            return str_release(&s);
        }
        }
    }
    if (name[0] >= '0' && name[0] <= '9') {
        int n = atoi(name);

        if (n == 0)
            return xstrdup(arg0);
        if (n > posparams.argc)
            return NULL;
        return xstrdup(posparams.argv[n - 1]);
    }
    {
        const char *v = getvar(name);

        return v != NULL ? xstrdup(v) : NULL;
    }
}

static void add_params(struct xbuf *xb, int dq, int at)
{
    if (dq && at) {
        for (int i = 0; i < posparams.argc; i++) {
            if (i > 0)
                xb_add(xb, 0, XBRK);
            xb_add(xb, 0, XEMP);
            xb_addv(xb, posparams.argv[i], 1);
        }
    } else if (dq) {
        const char *ifs = ifs_value();

        for (int i = 0; i < posparams.argc; i++) {
            if (i > 0 && ifs[0] != '\0')
                xb_add(xb, (unsigned char) ifs[0], XQ);
            xb_addv(xb, posparams.argv[i], 1);
        }
        if (posparams.argc == 0)
            xb_add(xb, 0, XEMP);
    } else {
        for (int i = 0; i < posparams.argc; i++) {
            if (i > 0)
                xb_add(xb, 0, XSBRK);
            xb_addv(xb, posparams.argv[i], 0);
        }
    }
}

static void unset_error(const char *name) __attribute__((noreturn));

static void unset_error(const char *name)
{
    sh_error("%s: parameter not set", name);
}

/* Pattern removal: op '#' '##' (H) '%' '%%' (P) */
static char *remove_pattern(const char *val, const char *pat, int op)
{
    size_t len = strlen(val);
    char *tmp = xstrdup(val);
    char *res = NULL;

    switch (op) {
    case '#':
    case 'H':
        for (size_t k = 0; k <= len; k++) {
            size_t i = op == '#' ? k : len - k;
            char save = tmp[i];
            int m;

            tmp[i] = '\0';
            m = pmatch(pat, tmp);
            tmp[i] = save;
            if (m) {
                res = xstrdup(val + i);
                break;
            }
        }
        break;
    case '%':
    case 'P':
        for (size_t k = 0; k <= len; k++) {
            size_t i = op == '%' ? len - k : k;

            if (pmatch(pat, val + i)) {
                res = xstrndup(val, i);
                break;
            }
        }
        break;
    }
    free(tmp);
    return res != NULL ? res : xstrdup(val);
}

static int is_special_param(int c)
{
    return c != '\0' && strchr("@*#?$!-0", c) != NULL;
}

/* ${...}: body is the text between the braces */
static void expand_brace(struct xbuf *xb, const char *body, size_t blen, int dq)
{
    char name[64];
    size_t i = 0, nl = 0;
    int length = 0, colon = 0, op = 0;
    const char *word = NULL;
    size_t wlen = 0;
    char *val;
    int set, multi;

    /* ${#name}: length, unless it is ${#}, ${#-...}, ${#:-...} etc. */
    if (blen > 1 && body[0] == '#' &&
        (is_name_char((unsigned char) body[1]) || (is_special_param(body[1]) && blen == 2)))
    {
        length = 1;
        i = 1;
    }
    if (i < blen && is_name_start((unsigned char) body[i])) {
        while (i < blen && is_name_char((unsigned char) body[i]) && nl < sizeof(name) - 1)
            name[nl++] = body[i++];
    } else if (i < blen && body[i] >= '0' && body[i] <= '9') {
        while (i < blen && body[i] >= '0' && body[i] <= '9' && nl < sizeof(name) - 1)
            name[nl++] = body[i++];
    } else if (i < blen && is_special_param(body[i])) {
        name[nl++] = body[i++];
    }
    name[nl] = '\0';
    if (nl == 0 || (length && i != blen))
        sh_error("${%.*s}: bad substitution", (int) blen, body);
    if (i < blen) {
        char c = body[i];

        if (c == ':' && i + 1 < blen && strchr("-=?+", body[i + 1]) != NULL) {
            colon = 1;
            op = body[i + 1];
            i += 2;
        } else if (strchr("-=?+", c) != NULL) {
            op = c;
            i++;
        } else if (c == '%' || c == '#') {
            op = c;
            i++;
            if (i < blen && body[i] == c) {
                op = c == '%' ? 'P' : 'H';
                i++;
            }
        } else {
            sh_error("${%.*s}: bad substitution", (int) blen, body);
        }
        word = body + i;
        wlen = blen - i;
    }

    multi = strcmp(name, "@") == 0 || strcmp(name, "*") == 0;
    val = param_value(name);
    set = val != NULL;

    if (length) {
        char buf[32];

        if (!set && opt.nounset && !multi)
            unset_error(name);
        if (multi)
            snprintf(buf, sizeof(buf), "%d", posparams.argc);
        else
            snprintf(buf, sizeof(buf), "%d", set ? (int) strlen(val) : 0);
        xb_addv(xb, buf, dq);
        free(val);
        return;
    }

    switch (op) {
    case 0:
        if (!set && opt.nounset && !multi)
            unset_error(name);
        if (multi)
            add_params(xb, dq, name[0] == '@');
        else if (set)
            xb_addv(xb, val, dq);
        break;
    case '-':
    case '+': {
        int null = !set || (colon && *val == '\0');
        int use_word = op == '-' ? null : !null;

        if (use_word)
            expand_part(xb, word, wlen, dq ? CX_DQ : 0);
        else if (op == '-' && multi)
            add_params(xb, dq, name[0] == '@');
        else if (op == '-')
            xb_addv(xb, val, dq);
        break;
    }
    case '=':
        if (!set || (colon && *val == '\0')) {
            char *nv = expand_sub_string(word, wlen, dq ? CX_DQ : 0);

            if (!is_name(name)) {
                free(nv);
                free(val);
                sh_error("%s: cannot assign in this way", name);
            }
            if (setvar(name, nv, 0) < 0) {
                free(nv);
                free(val);
                sh_error("%s: is read only", name);
            }
            xb_addv(xb, nv, dq);
            free(nv);
        } else {
            xb_addv(xb, val, dq);
        }
        break;
    case '?':
        if (!set || (colon && *val == '\0')) {
            char *msg = wlen > 0 ? expand_sub_string(word, wlen, CX_DQ)
                                 : xstrdup(set ? "parameter null" : "parameter not set");

            sh_warn("%s: %s", name, msg);
            free(msg);
            free(val);
            sh_abort(2);
        }
        xb_addv(xb, val, dq);
        break;
    default: {
        char *pat, *res;

        if (!set && opt.nounset)
            unset_error(name);
        pat = expand_sub_pattern(word, wlen);
        res = remove_pattern(set ? val : "", pat, op);
        xb_addv(xb, res, dq);
        free(pat);
        free(res);
        break;
    }
    }
    free(val);
}

/* ------------------------------------------------------------------ substitutions */

char *cmdsubst_output(struct node *n)
{
    struct str out;
    int fds[2], st = 0;
    pid_t pid;
    char buf[1024];
    ssize_t r;

    str_init(&out);
    flushall();
    if (pipe(fds) < 0)
        sh_error("pipe: %s", strerror(errno));
    pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        sh_error("fork: %s", strerror(errno));
    }
    if (pid == 0) {
        close(fds[0]);
        if (fds[1] != 1) {
            dup2(fds[1], 1);
            close(fds[1]);
        }
        subshell_enter(0);
        sh_exit(exec_node(n, EV_EXIT));
    }
    close(fds[1]);
    for (;;) {
        r = read(fds[0], buf, sizeof(buf));
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        str_addn(&out, buf, (size_t) r);
    }
    close(fds[0]);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    cmdsubst_status = wait_status(st);
    while (out.len > 0 && out.s[out.len - 1] == '\n')
        out.len--;
    str_cstr(&out);
    return str_release(&out);
}

static void add_cmdsubst(struct xbuf *xb, struct node *n, int dq)
{
    char *out = cmdsubst_output(n);

    xb_addv(xb, out, dq);
    free(out);
}

static void run_subst_text(struct xbuf *xb, const char *text, size_t len, int dq)
{
    struct arena *a = arena_new();
    char *t = xmalloc(len + 3);
    size_t used;
    struct node *n;

    memcpy(t, text, len);
    t[len] = '\n';
    t[len + 1] = ')';
    t[len + 2] = '\0';
    n = parse_cmdsubst(a, t, len + 2, &used);
    free(t);
    add_cmdsubst(xb, n, dq);
    arena_free(a);
}

/* `...`: unescapes \\ \` \$ (and \" inside double quotes) */
static size_t expand_backquote(struct xbuf *xb, const char *s, size_t len, size_t i, int dq)
{
    size_t end = skip_bquote(s, len, i) - 1;
    struct str t;

    str_init(&t);
    for (size_t k = i + 1; k < end && k < len; k++) {
        if (s[k] == '\\' && k + 1 < end &&
            (s[k + 1] == '\\' || s[k + 1] == '`' || s[k + 1] == '$' || (dq && s[k + 1] == '"')))
            k++;
        str_addc(&t, s[k]);
    }
    run_subst_text(xb, t.s ? t.s : "", t.len, dq);
    str_free(&t);
    return end + 1;
}

/* $'...': s[i] is the quote; C escapes, the result is quoted */
static size_t expand_ansi(struct xbuf *xb, const char *s, size_t len, size_t i)
{
    xb_add(xb, 0, XEMP);
    for (i++; i < len && s[i] != '\''; i++) {
        int c = (unsigned char) s[i];

        if (c == '\\' && i + 1 < len) {
            int v = 0, n;

            c = (unsigned char) s[++i];
            switch (c) {
            case 'a': c = '\a'; break;
            case 'b': c = '\b'; break;
            case 'e': case 'E': c = 033; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'v': c = '\v'; break;
            case 'x':
                for (n = 0; n < 2 && i + 1 < len && isxdigit((unsigned char) s[i + 1]); n++) {
                    char d = s[++i];

                    v = v * 16 + (d <= '9' ? d - '0' : (d | 0x20) - 'a' + 10);
                }
                c = v;
                break;
            case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
                v = c - '0';
                for (n = 1; n < 3 && i + 1 < len && s[i + 1] >= '0' && s[i + 1] <= '7'; n++)
                    v = v * 8 + (s[++i] - '0');
                c = v;
                break;
            default:
                break;  /* \\ \' \" and others: the character itself */
            }
        }
        if (c != 0)
            xb_add(xb, c, XQ);
    }
    return i + 1;
}

static size_t expand_dollar(struct xbuf *xb, const char *s, size_t len, size_t i, int dq)
{
    size_t j = i + 1;
    char c;

    if (j >= len) {
        xb_add(xb, '$', dq ? XQ : 0);
        return j;
    }
    c = s[j];
    if (c == '\'' && !dq)
        return expand_ansi(xb, s, len, j);
    if (c == '{') {
        size_t k = skip_to(s, len, j + 1, '}');

        expand_brace(xb, s + j + 1, k - (j + 1), dq);
        return k + 1;
    }
    if (c == '(') {
        if (j + 1 < len && s[j + 1] == '(') {
            size_t k = skip_to(s, len, j + 2, ')');   /* first ')' of '))' */
            char *expr = expand_sub_string(s + j + 2, k - (j + 2), CX_NOTILDE);
            intmax_t v;
            char buf[32];

            if (arith_eval(expr, &v) < 0) {
                free(expr);
                sh_abort(2);
            }
            free(expr);
            snprintf(buf, sizeof(buf), "%jd", v);
            xb_addv(xb, buf, dq);
            return k + 2;
        } else {
            struct arena *a = arena_new();
            size_t used;
            struct node *n = parse_cmdsubst(a, s + j + 1, len - (j + 1), &used);

            add_cmdsubst(xb, n, dq);
            arena_free(a);
            return j + 1 + used;
        }
    }
    if (is_name_start((unsigned char) c)) {
        size_t k = j;
        char *name, *val;

        while (k < len && is_name_char((unsigned char) s[k]))
            k++;
        name = xstrndup(s + j, k - j);
        val = param_value(name);
        if (val == NULL && opt.nounset) {
            char tmp[64];

            snprintf(tmp, sizeof(tmp), "%s", name);
            free(name);
            unset_error(tmp);
        }
        if (val != NULL)
            xb_addv(xb, val, dq);
        free(name);
        free(val);
        return k;
    }
    if (c == '@' || c == '*') {
        add_params(xb, dq, c == '@');
        return j + 1;
    }
    if ((c >= '0' && c <= '9') || strchr("#?$!-", c) != NULL) {
        char name[2] = { c, '\0' };
        char *val = param_value(name);

        if (val == NULL && opt.nounset)
            unset_error(name);
        if (val != NULL)
            xb_addv(xb, val, dq);
        free(val);
        return j + 1;
    }
    xb_add(xb, '$', dq ? XQ : 0);
    return j;
}

/* ~ or ~user at s[i]; returns the index after the prefix */
static size_t expand_tilde(struct xbuf *xb, const char *s, size_t len, size_t i, int ctx)
{
    size_t j = i + 1;
    const char *home = NULL;
    char *user;

    while (j < len && s[j] != '/' && !((ctx & CX_ASSIGN) && s[j] == ':')) {
        if (strchr("'\"\\$`", s[j]) != NULL) {
            xb_add(xb, '~', 0);
            return i + 1;
        }
        j++;
    }
    user = xstrndup(s + i + 1, j - i - 1);
    if (user[0] == '\0') {
        home = getvar("HOME");
    } else {
        struct passwd *pw = getpwnam(user);

        if (pw != NULL)
            home = pw->pw_dir;
    }
    free(user);
    if (home == NULL) {
        xb_add(xb, '~', 0);
        return i + 1;
    }
    xb_add(xb, 0, XEMP);
    for (const char *h = home; *h; h++)
        xb_add(xb, (unsigned char) *h, XQ);
    return j;
}

/* True if s starts with $@" or ${@}" (a quoted "$@" gives no field without parameters) */
static int quoted_at(const char *s, size_t len)
{
    return (len >= 3 && strncmp(s, "$@\"", 3) == 0) || (len >= 5 && strncmp(s, "${@}\"", 5) == 0);
}

static void expand_part(struct xbuf *xb, const char *s, size_t len, int ctx)
{
    int heredoc = (ctx & CX_HEREDOC) != 0;
    int dq = (ctx & CX_DQ) || heredoc;
    size_t i = 0;

    if (!dq && !(ctx & CX_NOTILDE) && len > 0 && s[0] == '~')
        i = expand_tilde(xb, s, len, 0, ctx);
    while (i < len) {
        char c = s[i];

        if (c == '\'' && !dq) {
            size_t end = skip_squote(s, len, i) - 1;

            xb_add(xb, 0, XEMP);
            for (size_t k = i + 1; k < end && k < len; k++)
                xb_add(xb, (unsigned char) s[k], XQ);
            i = end + 1;
        } else if (c == '"' && !heredoc) {
            if (!dq && !quoted_at(s + i + 1, len - i - 1))
                xb_add(xb, 0, XEMP);
            dq = !dq;
            i++;
        } else if (c == '\\') {
            if (i + 1 >= len) {
                xb_add(xb, '\\', XQ);
                i++;
                continue;
            }
            if (dq) {
                char d = s[i + 1];

                if (d == '$' || d == '`' || d == '\\' || d == '\n' || (d == '"' && !heredoc)) {
                    if (d != '\n')
                        xb_add(xb, (unsigned char) d, XQ);
                    i += 2;
                } else {
                    xb_add(xb, '\\', XQ);
                    i++;
                }
            } else {
                if (s[i + 1] != '\n')
                    xb_add(xb, (unsigned char) s[i + 1], XQ);
                i += 2;
            }
        } else if (c == '$') {
            i = expand_dollar(xb, s, len, i, dq);
        } else if (c == '`') {
            i = expand_backquote(xb, s, len, i, dq);
        } else if (c == ':' && (ctx & CX_ASSIGN) && !dq && i + 1 < len && s[i + 1] == '~') {
            xb_add(xb, ':', 0);
            i = expand_tilde(xb, s, len, i + 1, ctx);
        } else {
            xb_add(xb, (unsigned char) c, dq ? XQ : 0);
            i++;
        }
    }
}

/* ------------------------------------------------------------------ splitting and globbing */

static void emit_field(struct xbuf *x, struct strv *out)
{
    int magic = 0;
    struct str s;

    if (!opt.noglob) {
        for (size_t i = 0; i < x->len; i++)
            if (!(x->f[i] & (XQ | XMARK)) && strchr("*?[", x->c[i]) != NULL)
                magic = 1;
    }
    if (magic) {
        char *pat = xb_pattern(x, 0, x->len);
        glob_t g;

        memset(&g, 0, sizeof(g));
        if (glob(pat, 0, NULL, &g) == 0 && g.gl_pathc > 0) {
            for (size_t k = 0; k < g.gl_pathc; k++)
                strv_add(out, xstrdup(g.gl_pathv[k]));
            globfree(&g);
            free(pat);
            return;
        }
        globfree(&g);
        free(pat);
    }
    str_init(&s);
    for (size_t i = 0; i < x->len; i++)
        if (!(x->f[i] & XMARK))
            str_addc(&s, x->c[i]);
    str_cstr(&s);
    strv_add(out, str_release(&s));
}

static void split_fields(struct xbuf *x, struct strv *out)
{
    const char *ifs = ifs_value();
    struct xbuf f;
    int has = 0, after_ws = 0;

    xb_init(&f);
    for (size_t i = 0; i < x->len; i++) {
        int fl = x->f[i];
        char c = x->c[i];

        if (fl & (XBRK | XSBRK)) {
            if (has || (fl & XBRK))
                emit_field(&f, out);
            f.len = 0;
            has = 0;
            after_ws = 0;
            continue;
        }
        if (fl & XEMP) {
            has = 1;
            continue;
        }
        if ((fl & XSPL) && c != '\0' && strchr(ifs, c) != NULL) {
            if (c == ' ' || c == '\t' || c == '\n') {
                if (has) {
                    emit_field(&f, out);
                    f.len = 0;
                    has = 0;
                    after_ws = 1;
                }
            } else {
                if (has || !after_ws)
                    emit_field(&f, out);
                f.len = 0;
                has = 0;
                after_ws = 0;
            }
            continue;
        }
        xb_add(&f, (unsigned char) c, fl);
        has = 1;
        after_ws = 0;
    }
    if (has)
        emit_field(&f, out);
    xb_free(&f);
}

void expand_fields(char **words, int n, struct strv *out)
{
    for (int i = 0; i < n; i++) {
        struct xbuf x;

        xb_init(&x);
        expand_part(&x, words[i], strlen(words[i]), 0);
        split_fields(&x, out);
        xb_free(&x);
    }
}

char *expand_str(const char *word)
{
    return expand_sub_string(word, strlen(word), 0);
}

char *expand_assign(const char *word)
{
    return expand_sub_string(word, strlen(word), CX_ASSIGN);
}

char *expand_pattern(const char *word)
{
    struct xbuf x;
    char *r;

    xb_init(&x);
    expand_part(&x, word, strlen(word), 0);
    r = xb_pattern(&x, 0, x.len);
    xb_free(&x);
    return r;
}

char *expand_heredoc(const char *body)
{
    return expand_sub_string(body, strlen(body), CX_HEREDOC | CX_NOTILDE);
}

char *expand_prompt_str(const char *s)
{
    return expand_sub_string(s, strlen(s), CX_HEREDOC | CX_NOTILDE);
}

/* Quote removal without expansion (here-doc delimiters) */
char *unquote(const char *w, int *quoted)
{
    struct str s;
    int dq = 0;

    *quoted = 0;
    str_init(&s);
    for (size_t i = 0; w[i]; i++) {
        char c = w[i];

        if (c == '\'' && !dq) {
            *quoted = 1;
            for (i++; w[i] && w[i] != '\''; i++)
                str_addc(&s, w[i]);
            if (!w[i])
                break;
        } else if (c == '"') {
            *quoted = 1;
            dq = !dq;
        } else if (c == '\\' && w[i + 1]) {
            *quoted = 1;
            if (dq && strchr("$`\"\\\n", w[i + 1]) == NULL)
                str_addc(&s, '\\');
            str_addc(&s, w[++i]);
        } else {
            str_addc(&s, c);
        }
    }
    str_cstr(&s);
    return str_release(&s);
}

int pmatch(const char *pattern, const char *s)
{
    return fnmatch(pattern, s, 0) == 0;
}
