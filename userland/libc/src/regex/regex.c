/*
 * POSIX regular expressions (BRE and ERE).
 *
 * regcomp parses the pattern into a tree: sequences are linked through
 * node->next, groups/alternatives/repetitions have children. Unless the
 * pattern has backreferences, the tree is also compiled into an NFA program
 * that regexec simulates (Pike VM, one pass, no backtracking) to find the
 * leftmost-longest match in linear time; a backtracking matcher constrained
 * to that span then fills in the subexpressions. Patterns with
 * backreferences use the backtracking matcher alone, exploring the
 * alternatives for the longest match within a step budget.
 *
 * Supported: . [] [^] [:class:] [=c=] [.c.] * + ? {m,n} | () anchors,
 * backreferences \1-\9 (BRE, and ERE as an extension), GNU extensions
 * \< \> \b \B \w \W \s \S \` \' and, in BRE, \+ \? \|. Flags REG_EXTENDED,
 * REG_ICASE, REG_NOSUB, REG_NEWLINE; regexec flags REG_NOTBOL, REG_NOTEOL,
 * REG_STARTEND.
 */

#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <limits.h>

enum {
    N_CHAR, N_ANY, N_SET, N_BOL, N_EOL, N_WORDB, N_NWORDB, N_WBEG, N_WEND,
    N_BUFBEG, N_BUFEND, N_GROUP, N_ALT, N_REP, N_BACKREF, N_EMPTY
};

struct node {
    int type;
    int c;                  /* N_CHAR */
    int min, max;           /* N_REP, max < 0 = unbounded */
    int idx;                /* N_GROUP / N_BACKREF */
    unsigned char *set;     /* N_SET: 32 byte bitmap */
    struct node *child;     /* N_GROUP, N_REP: sequence; N_ALT: first branch */
    struct node *alt;       /* N_ALT branches are chained through alt */
    struct node *next;      /* next node in the sequence */
    struct node *all;       /* allocation list */
};

struct prog {
    struct node *root;
    struct node *nodes;
    int cflags;
    int nsub;
    int anchored;           /* starts with ^ (and no REG_NEWLINE) */
    struct inst *nfa;       /* NULL: backtracking only */
    int ninst;
};

/* NFA program */
enum { I_CHAR, I_ANY, I_SET, I_ASSERT, I_SPLIT, I_JMP, I_MATCH };

struct inst {
    int op;
    int arg;                    /* I_CHAR: character, I_ASSERT: node type */
    int x, y;                   /* I_SPLIT/I_JMP targets */
    const unsigned char *set;   /* I_SET */
};

/* ---- compiler ---- */

struct parser {
    const char *p;
    int cflags;
    int ext;
    int err;
    int nsub;
    int depth;
    struct prog *prog;
};

static struct node *new_node(struct parser *ps, int type)
{
    struct node *n = calloc(1, sizeof *n);

    if (!n) {
        ps->err = REG_ESPACE;
        return NULL;
    }
    n->type = type;
    n->all = ps->prog->nodes;
    ps->prog->nodes = n;
    return n;
}

static void set_add(unsigned char *set, int c)
{
    set[(unsigned char) c >> 3] |= (unsigned char) (1 << (c & 7));
}

static int set_has(const unsigned char *set, int c)
{
    return set[(unsigned char) c >> 3] & (1 << (c & 7));
}

static int class_by_name(const char *name, size_t len, unsigned char *set)
{
    static const struct { const char *name; int (*f)(int); } classes[] = {
        { "alnum", isalnum }, { "alpha", isalpha }, { "blank", isblank },
        { "cntrl", iscntrl }, { "digit", isdigit }, { "graph", isgraph },
        { "lower", islower }, { "print", isprint }, { "punct", ispunct },
        { "space", isspace }, { "upper", isupper }, { "xdigit", isxdigit },
    };
    size_t i;
    int c;

    for (i = 0; i < sizeof classes / sizeof classes[0]; i++) {
        if (strlen(classes[i].name) == len && !memcmp(classes[i].name, name, len)) {
            for (c = 0; c < 256; c++)
                if (classes[i].f(c))
                    set_add(set, c);
            return 0;
        }
    }
    return REG_ECTYPE;
}

static struct node *char_node(struct parser *ps, int c)
{
    struct node *n;

    if ((ps->cflags & REG_ICASE) && isalpha(c)) {
        n = new_node(ps, N_SET);
        if (!n)
            return NULL;
        n->set = calloc(32, 1);
        if (!n->set) {
            ps->err = REG_ESPACE;
            return NULL;
        }
        set_add(n->set, tolower(c));
        set_add(n->set, toupper(c));
        return n;
    }
    n = new_node(ps, N_CHAR);
    if (n)
        n->c = (unsigned char) c;
    return n;
}

static struct node *class_node(struct parser *ps, int (*f)(int), int under, int neg)
{
    struct node *n = new_node(ps, N_SET);
    int c;

    if (!n)
        return NULL;
    n->set = calloc(32, 1);
    if (!n->set) {
        ps->err = REG_ESPACE;
        return NULL;
    }
    for (c = 0; c < 256; c++) {
        int in = f(c) || (under && c == '_');
        if (in != neg)
            set_add(n->set, c);
    }
    if (neg && (ps->cflags & REG_NEWLINE))
        n->set['\n' >> 3] &= (unsigned char) ~(1 << ('\n' & 7));
    return n;
}

static struct node *parse_bracket(struct parser *ps)
{
    const char *p = ps->p;
    struct node *n = new_node(ps, N_SET);
    unsigned char *set;
    int neg = 0, first = 1, c;

    if (!n)
        return NULL;
    set = n->set = calloc(32, 1);
    if (!set) {
        ps->err = REG_ESPACE;
        return NULL;
    }
    if (*p == '^') {
        neg = 1;
        p++;
    }
    for (;;) {
        int lo, hi;

        if (!*p) {
            ps->err = REG_EBRACK;
            return NULL;
        }
        if (*p == ']' && !first)
            break;
        first = 0;
        if (p[0] == '[' && (p[1] == ':' || p[1] == '=' || p[1] == '.')) {
            char kind = p[1];
            const char *e = p + 2;
            while (*e && !(e[0] == kind && e[1] == ']'))
                e++;
            if (!*e) {
                ps->err = REG_EBRACK;
                return NULL;
            }
            if (kind == ':') {
                if ((ps->err = class_by_name(p + 2, (size_t) (e - p - 2), set)))
                    return NULL;
                p = e + 2;
                continue;
            }
            /* [=c=] and [.c.]: single characters only */
            if (e - p - 2 != 1) {
                ps->err = REG_ECOLLATE;
                return NULL;
            }
            lo = (unsigned char) p[2];
            p = e + 2;
        } else {
            lo = (unsigned char) *p++;
        }
        hi = lo;
        if (p[0] == '-' && p[1] && p[1] != ']') {
            p++;
            if (p[0] == '[' && p[1] == '.') {
                const char *e = strstr(p + 2, ".]");
                if (!e || e - p - 2 != 1) {
                    ps->err = REG_ECOLLATE;
                    return NULL;
                }
                hi = (unsigned char) p[2];
                p = e + 2;
            } else
                hi = (unsigned char) *p++;
            if (hi < lo) {
                ps->err = REG_ERANGE;
                return NULL;
            }
        }
        for (c = lo; c <= hi; c++) {
            set_add(set, c);
            if (ps->cflags & REG_ICASE) {
                set_add(set, tolower(c));
                set_add(set, toupper(c));
            }
        }
    }
    ps->p = p + 1;
    if (neg) {
        for (c = 0; c < 32; c++)
            set[c] = (unsigned char) ~set[c];
        if (ps->cflags & REG_NEWLINE)
            set['\n' >> 3] &= (unsigned char) ~(1 << ('\n' & 7));
        set[0] &= (unsigned char) ~1;   /* never match NUL */
    }
    return n;
}

static struct node *parse_alt(struct parser *ps);

/* Parses {m,n} after the opening brace; returns 0 on success */
static int parse_interval(struct parser *ps, int *min, int *max)
{
    const char *p = ps->p;
    long a = 0, b;

    if (!isdigit((unsigned char) *p))
        return REG_BADBR;
    while (isdigit((unsigned char) *p)) {
        a = a * 10 + (*p++ - '0');
        if (a > RE_DUP_MAX)
            return REG_BADBR;
    }
    b = a;
    if (*p == ',') {
        p++;
        if (isdigit((unsigned char) *p)) {
            b = 0;
            while (isdigit((unsigned char) *p)) {
                b = b * 10 + (*p++ - '0');
                if (b > RE_DUP_MAX)
                    return REG_BADBR;
            }
            if (b < a)
                return REG_BADBR;
        } else
            b = -1;
    }
    if (ps->ext) {
        if (*p != '}')
            return REG_EBRACE;
        p++;
    } else {
        if (p[0] != '\\' || p[1] != '}')
            return REG_EBRACE;
        p += 2;
    }
    ps->p = p;
    *min = (int) a;
    *max = (int) b;
    return 0;
}

/* Is the current position the end of a BRE/ERE branch (for '$' in BRE)? */
static int at_branch_end(struct parser *ps, const char *p)
{
    if (!*p)
        return 1;
    if (ps->ext)
        return *p == '|' || *p == ')';
    return p[0] == '\\' && (p[1] == ')' || p[1] == '|');
}

static struct node *parse_atom(struct parser *ps, int branch_start)
{
    const char *p = ps->p;
    struct node *n;
    int c = (unsigned char) *p;

    if (ps->ext) {
        switch (c) {
        case '(':
            ps->p = p + 1;
            n = new_node(ps, N_GROUP);
            if (!n)
                return NULL;
            n->idx = ++ps->nsub;
            if (++ps->depth > 200) {
                ps->err = REG_ESPACE;
                return NULL;
            }
            n->child = parse_alt(ps);
            ps->depth--;
            if (ps->err)
                return NULL;
            if (*ps->p != ')') {
                ps->err = REG_EPAREN;
                return NULL;
            }
            ps->p++;
            return n;
        case '^':
            ps->p = p + 1;
            return new_node(ps, N_BOL);
        case '$':
            ps->p = p + 1;
            return new_node(ps, N_EOL);
        case '*':
        case '+':
        case '?':
            if (branch_start) {
                /* repetition with nothing to repeat: literal (as GNU) */
                ps->p = p + 1;
                return char_node(ps, c);
            }
            ps->err = REG_BADRPT;
            return NULL;
        case '{':
            if (branch_start || !isdigit((unsigned char) p[1])) {
                ps->p = p + 1;
                return char_node(ps, c);
            }
            ps->err = REG_BADRPT;
            return NULL;
        }
    } else {
        if (c == '^' && branch_start) {
            ps->p = p + 1;
            return new_node(ps, N_BOL);
        }
        if (c == '$' && at_branch_end(ps, p + 1)) {
            ps->p = p + 1;
            return new_node(ps, N_EOL);
        }
        if (c == '*' && branch_start) {
            ps->p = p + 1;
            return char_node(ps, c);
        }
        if (c == '\\' && p[1] == '(') {
            ps->p = p + 2;
            n = new_node(ps, N_GROUP);
            if (!n)
                return NULL;
            n->idx = ++ps->nsub;
            if (++ps->depth > 200) {
                ps->err = REG_ESPACE;
                return NULL;
            }
            n->child = parse_alt(ps);
            ps->depth--;
            if (ps->err)
                return NULL;
            if (ps->p[0] != '\\' || ps->p[1] != ')') {
                ps->err = REG_EPAREN;
                return NULL;
            }
            ps->p += 2;
            return n;
        }
    }
    switch (c) {
    case '.':
        ps->p = p + 1;
        if (ps->cflags & REG_NEWLINE) {
            n = new_node(ps, N_SET);
            if (!n)
                return NULL;
            n->set = calloc(32, 1);
            if (!n->set) {
                ps->err = REG_ESPACE;
                return NULL;
            }
            memset(n->set, 0xff, 32);
            n->set[0] &= (unsigned char) ~1;
            n->set['\n' >> 3] &= (unsigned char) ~(1 << ('\n' & 7));
            return n;
        }
        return new_node(ps, N_ANY);
    case '[':
        ps->p = p + 1;
        return parse_bracket(ps);
    case '\\':
        c = (unsigned char) p[1];
        if (!c) {
            ps->err = REG_EESCAPE;
            return NULL;
        }
        ps->p = p + 2;
        if (c >= '1' && c <= '9') {
            if (c - '0' > ps->nsub) {
                ps->err = REG_ESUBREG;
                return NULL;
            }
            n = new_node(ps, N_BACKREF);
            if (n)
                n->idx = c - '0';
            return n;
        }
        switch (c) {
        case '<': return new_node(ps, N_WBEG);
        case '>': return new_node(ps, N_WEND);
        case 'b': return new_node(ps, N_WORDB);
        case 'B': return new_node(ps, N_NWORDB);
        case '`': return new_node(ps, N_BUFBEG);
        case '\'': return new_node(ps, N_BUFEND);
        case 'w': return class_node(ps, isalnum, 1, 0);
        case 'W': return class_node(ps, isalnum, 1, 1);
        case 's': return class_node(ps, isspace, 0, 0);
        case 'S': return class_node(ps, isspace, 0, 1);
        case 'n': return char_node(ps, '\n');
        case 't': return char_node(ps, '\t');
        }
        return char_node(ps, c);
    case 0:
        return NULL;
    }
    ps->p = p + 1;
    return char_node(ps, c);
}

/* Parses a repetition operator after an atom; returns 1 if one was found */
static int parse_rep(struct parser *ps, int *min, int *max)
{
    const char *p = ps->p;

    if (*p == '*') {
        ps->p = p + 1;
        *min = 0;
        *max = -1;
        return 1;
    }
    if (ps->ext) {
        if (*p == '+' || *p == '?') {
            ps->p = p + 1;
            *min = *p == '+';
            *max = *p == '+' ? -1 : 1;
            return 1;
        }
        if (*p == '{' && isdigit((unsigned char) p[1])) {
            ps->p = p + 1;
            if ((ps->err = parse_interval(ps, min, max)))
                return 0;
            return 1;
        }
        return 0;
    }
    if (p[0] == '\\' && (p[1] == '+' || p[1] == '?')) {
        ps->p = p + 2;
        *min = p[1] == '+';
        *max = p[1] == '+' ? -1 : 1;
        return 1;
    }
    if (p[0] == '\\' && p[1] == '{') {
        ps->p = p + 2;
        if ((ps->err = parse_interval(ps, min, max)))
            return 0;
        return 1;
    }
    return 0;
}

static int branch_end(struct parser *ps)
{
    const char *p = ps->p;

    if (!*p)
        return 1;
    if (ps->ext)
        return *p == '|' || (*p == ')' && ps->depth > 0);
    return p[0] == '\\' && (p[1] == '|' || (p[1] == ')' && ps->depth > 0));
}

static struct node *parse_branch(struct parser *ps)
{
    struct node *head = NULL, *tail = NULL, *atom;
    int start = 1;

    while (!branch_end(ps)) {
        int min, max;

        if (ps->ext && *ps->p == ')' && ps->depth == 0) {
            /* unmatched ')' is literal in ERE */
            ps->p++;
            atom = char_node(ps, ')');
        } else
            atom = parse_atom(ps, start);
        if (!atom) {
            if (!ps->err)
                ps->err = REG_BADPAT;
            return NULL;
        }
        start = 0;
        while (parse_rep(ps, &min, &max)) {
            struct node *r;
            if (atom->type == N_BOL || atom->type == N_EOL) {
                if (!ps->ext)
                    break;
            }
            r = new_node(ps, N_REP);
            if (!r)
                return NULL;
            r->child = atom;
            r->min = min;
            r->max = max;
            atom = r;
        }
        if (ps->err)
            return NULL;
        if (tail)
            tail->next = atom;
        else
            head = atom;
        tail = atom;
        /* BRE: after \( or \| a '^' is an anchor again */
    }
    if (!head)
        head = new_node(ps, N_EMPTY);
    return head;
}

static struct node *parse_alt(struct parser *ps)
{
    struct node *first = parse_branch(ps), *alt, *last;

    if (!first)
        return NULL;
    if (!(ps->ext ? *ps->p == '|' : (ps->p[0] == '\\' && ps->p[1] == '|')))
        return first;
    alt = new_node(ps, N_ALT);
    if (!alt)
        return NULL;
    alt->child = first;
    last = first;
    /* branches: child, then child->alt chain (stored on separate holder nodes) */
    {
        struct node *holder = new_node(ps, N_EMPTY), *h;
        if (!holder)
            return NULL;
        holder->child = first;
        alt->child = holder;
        h = holder;
        while (ps->ext ? *ps->p == '|' : (ps->p[0] == '\\' && ps->p[1] == '|')) {
            struct node *b, *nh;
            ps->p += ps->ext ? 1 : 2;
            b = parse_branch(ps);
            if (!b)
                return NULL;
            nh = new_node(ps, N_EMPTY);
            if (!nh)
                return NULL;
            nh->child = b;
            h->alt = nh;
            h = nh;
        }
    }
    (void) last;
    return alt;
}


/* ---- NFA compiler ---- */

#define NFA_MAX 20000   /* larger programs (huge counted repetitions) use backtracking */

struct nfagen {
    struct inst *code;
    int n, cap;
    int fail;
};

static int emit(struct nfagen *g, int op, int arg)
{
    if (g->fail)
        return 0;
    if (g->n >= NFA_MAX) {
        g->fail = 1;
        return 0;
    }
    if (g->n == g->cap) {
        int nc = g->cap ? g->cap * 2 : 64;
        struct inst *c;
        if (nc > NFA_MAX)
            nc = NFA_MAX;
        c = realloc(g->code, (size_t) nc * sizeof *c);
        if (!c) {
            g->fail = 1;
            return 0;
        }
        g->code = c;
        g->cap = nc;
    }
    g->code[g->n].op = op;
    g->code[g->n].arg = arg;
    g->code[g->n].x = g->code[g->n].y = 0;
    g->code[g->n].set = NULL;
    return g->n++;
}

static void gen_seq(struct nfagen *g, const struct node *n);

static void gen_node(struct nfagen *g, const struct node *n)
{
    int i, l, j;

    switch (n->type) {
    case N_CHAR:
        emit(g, I_CHAR, n->c);
        break;
    case N_ANY:
        emit(g, I_ANY, 0);
        break;
    case N_SET:
        i = emit(g, I_SET, 0);
        if (!g->fail)
            g->code[i].set = n->set;
        break;
    case N_BOL: case N_EOL: case N_WORDB: case N_NWORDB: case N_WBEG: case N_WEND:
    case N_BUFBEG: case N_BUFEND:
        emit(g, I_ASSERT, n->type);
        break;
    case N_EMPTY:
        break;
    case N_GROUP:
        gen_seq(g, n->child);
        break;
    case N_ALT: {
        /* SPLIT branch, next; branch; JMP end; ... last branch */
        int jumps[64], nj = 0;
        const struct node *h;
        for (h = n->child; h; h = h->alt) {
            if (h->alt) {
                i = emit(g, I_SPLIT, 0);
                gen_seq(g, h->child);
                if (nj < 64)
                    jumps[nj++] = emit(g, I_JMP, 0);
                else
                    g->fail = 1;
                if (g->fail)
                    return;
                g->code[i].x = i + 1;
                g->code[i].y = g->n;
            } else
                gen_seq(g, h->child);
        }
        for (j = 0; j < nj && !g->fail; j++)
            g->code[jumps[j]].x = g->n;
        break;
    }
    case N_REP: {
        int ends[256], ne = 0;
        for (i = 0; i < n->min; i++)
            gen_seq(g, n->child);
        if (n->max < 0) {
            l = emit(g, I_SPLIT, 0);
            gen_seq(g, n->child);
            j = emit(g, I_JMP, 0);
            if (g->fail)
                return;
            g->code[j].x = l;
            g->code[l].x = l + 1;
            g->code[l].y = g->n;
        } else {
            for (i = n->min; i < n->max; i++) {
                l = emit(g, I_SPLIT, 0);
                if (ne < 256)
                    ends[ne++] = l;
                else
                    g->fail = 1;
                gen_seq(g, n->child);
                if (g->fail)
                    return;
                g->code[l].x = l + 1;
            }
            for (j = 0; j < ne && !g->fail; j++)
                g->code[ends[j]].y = g->n;
        }
        break;
    }
    default:    /* N_BACKREF */
        g->fail = 1;
        break;
    }
}

static void gen_seq(struct nfagen *g, const struct node *n)
{
    for (; n && !g->fail; n = n->next)
        gen_node(g, n);
}

static void nfa_compile(struct prog *pr)
{
    struct nfagen g;

    memset(&g, 0, sizeof g);
    gen_seq(&g, pr->root);
    emit(&g, I_MATCH, 0);
    if (g.fail) {
        free(g.code);
        return;
    }
    pr->nfa = g.code;
    pr->ninst = g.n;
}

static void prog_free(struct prog *pr)
{
    struct node *n = pr->nodes, *nx;

    while (n) {
        nx = n->all;
        free(n->set);
        free(n);
        n = nx;
    }
    free(pr->nfa);
    free(pr);
}

int regcomp(regex_t *restrict re, const char *restrict pattern, int cflags)
{
    struct parser ps;
    struct prog *pr = calloc(1, sizeof *pr);

    if (!pr)
        return REG_ESPACE;
    memset(&ps, 0, sizeof ps);
    ps.p = pattern;
    ps.cflags = cflags;
    ps.ext = cflags & REG_EXTENDED;
    ps.prog = pr;
    pr->root = parse_alt(&ps);
    if (!ps.err && *ps.p)
        ps.err = ps.ext ? REG_EPAREN : REG_EPAREN;
    if (ps.err || !pr->root) {
        prog_free(pr);
        return ps.err ? ps.err : REG_BADPAT;
    }
    pr->cflags = cflags;
    pr->nsub = ps.nsub;
    pr->anchored = pr->root->type == N_BOL && !(cflags & REG_NEWLINE);
    nfa_compile(pr);
    re->re_nsub = (size_t) ps.nsub;
    re->__prog = pr;
    re->__cflags = cflags;
    return 0;
}

void regfree(regex_t *re)
{
    if (re->__prog)
        prog_free(re->__prog);
    re->__prog = NULL;
}

/* ---- matcher ---- */

#define MAXSUB 10       /* backreferences only go to \9; more groups are tracked too */

enum { K_SEQ, K_GROUP, K_REP };

struct cont {
    int kind;
    const struct node *n;
    int count;
    const char *start;
    const struct cont *next;
};

struct mstate {
    const char *begin, *end;    /* subject */
    const char *bol;            /* start of the whole string (for ^ and \`) */
    int eflags, cflags;
    int nsub;
    regoff_t *cur;              /* 2 * (nsub + 1): so/eo pairs relative to begin */
    regoff_t *best;
    const char *best_end;
    int longest;                /* explore for the longest match */
    long steps, budget;
    int stop;
    const char *target;         /* only a match ending here counts (NFA found it) */
};

static int is_word(int c)
{
    return c == '_' || isalnum(c);
}

static int at_bol(struct mstate *ms, const char *s)
{
    if (s == ms->bol)
        return !(ms->eflags & REG_NOTBOL);
    return (ms->cflags & REG_NEWLINE) && s[-1] == '\n';
}

static int at_eol(struct mstate *ms, const char *s)
{
    if (s == ms->end)
        return !(ms->eflags & REG_NOTEOL);
    return (ms->cflags & REG_NEWLINE) && *s == '\n';
}

static int single_match(struct mstate *ms, const struct node *n, const char *s)
{
    int c;

    if (s >= ms->end)
        return 0;
    c = (unsigned char) *s;
    switch (n->type) {
    case N_CHAR:
        return c == n->c;
    case N_ANY:
        (void) c;
        return 1;
    case N_SET:
        return set_has(n->set, c) != 0;
    }
    return 0;
}

static int is_single(const struct node *n)
{
    return (n->type == N_CHAR || n->type == N_ANY || n->type == N_SET) && !n->next;
}

static int m(struct mstate *ms, const struct node *n, const char *s, const struct cont *k);

static int success(struct mstate *ms, const char *s)
{
    if (ms->target) {
        if (s != ms->target)
            return 0;
        ms->best_end = s;
        memcpy(ms->best, ms->cur, (size_t) (ms->nsub + 1) * 2 * sizeof(regoff_t));
        ms->stop = 1;
        return 1;
    }
    if (!ms->longest)
        return 1;
    if (!ms->best_end || s > ms->best_end) {
        ms->best_end = s;
        memcpy(ms->best, ms->cur, (size_t) (ms->nsub + 1) * 2 * sizeof(regoff_t));
        if (s == ms->end) {
            ms->stop = 1;   /* cannot get longer */
            return 1;
        }
    }
    if (ms->budget < 0)
        ms->budget = ms->steps + 1000000;
    return 0;
}

static int rep(struct mstate *ms, const struct node *r, int cnt, const char *s, const struct cont *k)
{
    if (is_single(r->child)) {
        /* greedy run over single characters without recursion per character */
        const char *p = s;
        long most = r->max < 0 ? LONG_MAX : (long) (r->max - cnt);
        long i, got = 0;
        while (got < most && single_match(ms, r->child, p)) {
            p++;
            got++;
        }
        for (i = got; i >= (long) (r->min - cnt) && i >= 0; i--) {
            if (m(ms, r->next, s + i, k))
                return 1;
            if (ms->stop)
                return 1;
        }
        return 0;
    }
    if (r->max < 0 || cnt < r->max) {
        struct cont f;
        f.kind = K_REP;
        f.n = r;
        f.count = cnt;
        f.start = s;
        f.next = k;
        if (m(ms, r->child, s, &f))
            return 1;
        if (ms->stop)
            return 1;
    }
    if (cnt >= r->min)
        return m(ms, r->next, s, k);
    return 0;
}

static int m(struct mstate *ms, const struct node *n, const char *s, const struct cont *k)
{
    for (;;) {
        if (++ms->steps > ms->budget && ms->budget >= 0) {
            ms->stop = 1;
            return 1;
        }
        if (ms->steps > 50000000L) {
            ms->stop = 1;
            return 1;
        }
        if (!n) {
            if (!k)
                return success(ms, s);
            switch (k->kind) {
            case K_SEQ:
                n = k->n;
                k = k->next;
                continue;
            case K_GROUP: {
                int idx = k->n->idx;
                regoff_t oso = ms->cur[2 * idx], oeo = ms->cur[2 * idx + 1];
                int r;
                ms->cur[2 * idx] = k->start - ms->begin;
                ms->cur[2 * idx + 1] = s - ms->begin;
                r = m(ms, k->n->next, s, k->next);
                if (!r || ms->longest) {
                    ms->cur[2 * idx] = oso;
                    ms->cur[2 * idx + 1] = oeo;
                }
                return r;
            }
            case K_REP: {
                const struct node *r = k->n;
                if (s == k->start)  /* empty iteration: stop repeating */
                    return m(ms, r->next, s, k->next);
                return rep(ms, r, k->count + 1, s, k->next);
            }
            }
            return 0;
        }
        switch (n->type) {
        case N_CHAR:
        case N_ANY:
        case N_SET:
            if (!single_match(ms, n, s))
                return 0;
            s++;
            n = n->next;
            continue;
        case N_EMPTY:
            n = n->next;
            continue;
        case N_BOL:
            if (!at_bol(ms, s))
                return 0;
            n = n->next;
            continue;
        case N_EOL:
            if (!at_eol(ms, s))
                return 0;
            n = n->next;
            continue;
        case N_BUFBEG:
            if (s != ms->bol)
                return 0;
            n = n->next;
            continue;
        case N_BUFEND:
            if (s != ms->end)
                return 0;
            n = n->next;
            continue;
        case N_WORDB:
        case N_NWORDB:
        case N_WBEG:
        case N_WEND: {
            int before = s > ms->bol && is_word((unsigned char) s[-1]);
            int after = s < ms->end && is_word((unsigned char) *s);
            int ok = n->type == N_WORDB ? before != after :
                     n->type == N_NWORDB ? before == after :
                     n->type == N_WBEG ? !before && after : before && !after;
            if (!ok)
                return 0;
            n = n->next;
            continue;
        }
        case N_BACKREF: {
            regoff_t so = ms->cur[2 * n->idx], eo = ms->cur[2 * n->idx + 1];
            size_t len;
            if (so < 0 || eo < so)
                return 0;
            len = (size_t) (eo - so);
            if ((size_t) (ms->end - s) < len)
                return 0;
            if (ms->cflags & REG_ICASE) {
                size_t i;
                for (i = 0; i < len; i++)
                    if (tolower((unsigned char) ms->begin[so + (regoff_t) i]) != tolower((unsigned char) s[i]))
                        return 0;
            } else if (memcmp(ms->begin + so, s, len))
                return 0;
            s += len;
            n = n->next;
            continue;
        }
        case N_GROUP: {
            struct cont f;
            f.kind = K_GROUP;
            f.n = n;
            f.count = 0;
            f.start = s;
            f.next = k;
            return m(ms, n->child, s, &f);
        }
        case N_ALT: {
            const struct node *h;
            struct cont f;
            f.kind = K_SEQ;
            f.n = n->next;
            f.count = 0;
            f.start = s;
            f.next = k;
            for (h = n->child; h; h = h->alt) {
                if (m(ms, h->child, s, &f))
                    return 1;
                if (ms->stop)
                    return 1;
            }
            return 0;
        }
        case N_REP:
            return rep(ms, n, 0, s, k);
        }
        return 0;
    }
}


/* ---- NFA simulation ---- */

static int assert_ok(struct mstate *ms, int type, const char *s)
{
    int before, after;

    switch (type) {
    case N_BOL:
        return at_bol(ms, s);
    case N_EOL:
        return at_eol(ms, s);
    case N_BUFBEG:
        return s == ms->bol;
    case N_BUFEND:
        return s == ms->end;
    }
    before = s > ms->bol && is_word((unsigned char) s[-1]);
    after = s < ms->end && is_word((unsigned char) *s);
    switch (type) {
    case N_WORDB:
        return before != after;
    case N_NWORDB:
        return before == after;
    case N_WBEG:
        return !before && after;
    default:
        return before && !after;
    }
}

struct thr {
    int pc;
    const char *start;
};

struct pike {
    const struct inst *code;
    struct mstate *ms;
    unsigned *mark;     /* generation in which a pc was added */
    unsigned gen;
    int *stack;
    const char *so, *eo;    /* best match so far */
};

/* Adds pc and its epsilon closure at position s to list l */
static void add_thread(struct pike *pk, struct thr *l, int *ln, int pc, const char *start, const char *s)
{
    int sp = 0;

    if (pk->mark[pc] == pk->gen)
        return;
    pk->mark[pc] = pk->gen;
    pk->stack[sp++] = pc;
    while (sp) {
        const struct inst *in;
        pc = pk->stack[--sp];
        in = &pk->code[pc];
        switch (in->op) {
        case I_JMP:
            if (pk->mark[in->x] != pk->gen) {
                pk->mark[in->x] = pk->gen;
                pk->stack[sp++] = in->x;
            }
            break;
        case I_SPLIT:
            if (pk->mark[in->y] != pk->gen) {
                pk->mark[in->y] = pk->gen;
                pk->stack[sp++] = in->y;
            }
            if (pk->mark[in->x] != pk->gen) {
                pk->mark[in->x] = pk->gen;
                pk->stack[sp++] = in->x;
            }
            break;
        case I_ASSERT:
            if (assert_ok(pk->ms, in->arg, s) && pk->mark[pc + 1] != pk->gen) {
                pk->mark[pc + 1] = pk->gen;
                pk->stack[sp++] = pc + 1;
            }
            break;
        case I_MATCH:
            if (!pk->so || start < pk->so || (start == pk->so && s > pk->eo)) {
                pk->so = start;
                pk->eo = s;
            }
            break;
        default:
            l[(*ln)++].pc = pc;
            l[*ln - 1].start = start;
            break;
        }
    }
}

/* 1: match in [*so, *eo), 0: no match, -1: out of memory */
static int pike_run(const struct prog *pr, struct mstate *ms, const char *from, const char **so, const char **eo)
{
    struct pike pk;
    struct thr *cl, *nl, *tmp;
    int cn = 0, nn, i, n = pr->ninst;
    const char *s;
    void *mem;

    mem = malloc((size_t) n * (2 * sizeof(struct thr) + sizeof(unsigned) + sizeof(int)));
    if (!mem)
        return -1;
    cl = mem;
    nl = cl + n;
    pk.mark = (unsigned *) (nl + n);
    pk.stack = (int *) (pk.mark + n);
    memset(pk.mark, 0, (size_t) n * sizeof(unsigned));
    pk.code = pr->nfa;
    pk.ms = ms;
    pk.gen = 1;
    pk.so = pk.eo = NULL;

    for (s = from;; s++) {
        int c;
        if (!pk.so && (s == from || !pr->anchored))
            add_thread(&pk, cl, &cn, 0, s, s);
        if (s >= ms->end || (!cn && (pk.so || pr->anchored)))
            break;
        c = (unsigned char) *s;
        pk.gen++;
        nn = 0;
        for (i = 0; i < cn; i++) {
            const struct inst *in = &pk.code[cl[i].pc];
            int ok;
            if (pk.so && cl[i].start > pk.so)
                continue;   /* cannot beat the match already found */
            switch (in->op) {
            case I_CHAR: ok = c == in->arg; break;
            case I_ANY: ok = !((ms->cflags & REG_NEWLINE) && c == '\n'); break;
            default: ok = set_has(in->set, c) != 0; break;
            }
            if (ok)
                add_thread(&pk, nl, &nn, cl[i].pc + 1, cl[i].start, s + 1);
        }
        tmp = cl;
        cl = nl;
        nl = tmp;
        cn = nn;
        pk.gen++;
    }
    free(mem);
    if (!pk.so)
        return 0;
    *so = pk.so;
    *eo = pk.eo;
    return 1;
}

int regexec(const regex_t *restrict re, const char *restrict str, size_t nmatch,
            regmatch_t *restrict pm, int eflags)
{
    const struct prog *pr = re->__prog;
    struct mstate ms;
    regoff_t cur_s[2 * (MAXSUB + 1)], best_s[2 * (MAXSUB + 1)];
    regoff_t *cur = cur_s, *best = best_s;
    const char *start, *s;
    size_t i;
    int found = 0;

    if (!pr)
        return REG_BADPAT;
    if (pr->cflags & REG_NOSUB)
        nmatch = 0;
    memset(&ms, 0, sizeof ms);
    if (eflags & REG_STARTEND) {
        ms.begin = str;
        start = str + pm[0].rm_so;
        ms.end = str + pm[0].rm_eo;
    } else {
        ms.begin = str;
        start = str;
        ms.end = str + strlen(str);
    }
    ms.bol = str;
    ms.eflags = eflags;
    ms.cflags = pr->cflags;
    ms.nsub = pr->nsub;
    if (pr->nsub > MAXSUB) {
        cur = malloc(2 * (size_t) (pr->nsub + 1) * sizeof *cur);
        best = malloc(2 * (size_t) (pr->nsub + 1) * sizeof *best);
        if (!cur || !best) {
            if (cur != cur_s)
                free(cur);
            if (best != best_s)
                free(best);
            return REG_ESPACE;
        }
    }
    ms.cur = cur;
    ms.best = best;
    ms.longest = nmatch > 0;

    if (pr->nfa) {
        const char *so = NULL, *eo = NULL;
        int r = pike_run(pr, &ms, start, &so, &eo);
        if (r >= 0) {
            if (r && nmatch) {
                /* subexpressions: the first path that ends where the NFA match ends */
                for (i = 0; i < 2 * (size_t) (pr->nsub + 1); i++)
                    cur[i] = best[i] = -1;
                ms.target = eo;
                ms.budget = 1000000;
                m(&ms, pr->root, so, NULL);
                best[0] = so - ms.begin;
                best[1] = eo - ms.begin;
                for (i = 0; i < nmatch; i++) {
                    int ok = i == 0 || (ms.best_end && i <= (size_t) pr->nsub && best[2 * i] >= 0);
                    pm[i].rm_so = ok ? best[2 * i] : -1;
                    pm[i].rm_eo = ok ? best[2 * i + 1] : -1;
                }
            }
            if (cur != cur_s)
                free(cur);
            if (best != best_s)
                free(best);
            return r ? 0 : REG_NOMATCH;
        }
    }

    for (s = start; s <= ms.end; s++) {
        int r;
        for (i = 0; i < 2 * (size_t) (pr->nsub + 1); i++)
            cur[i] = -1;
        ms.best_end = NULL;
        ms.budget = -1;
        ms.stop = 0;
        r = m(&ms, pr->root, s, NULL);
        if ((ms.longest && ms.best_end) || (!ms.longest && r && !ms.stop)) {
            found = 1;
            break;
        }
        if (ms.steps > 50000000L)
            break;
        if (pr->anchored)
            break;
    }
    if (found && nmatch) {
        best[0] = s - ms.begin;
        best[1] = ms.best_end - ms.begin;
        for (i = 0; i < nmatch; i++) {
            if (i <= (size_t) pr->nsub && best[2 * i] >= 0 && best[2 * i + 1] >= 0) {
                pm[i].rm_so = best[2 * i];
                pm[i].rm_eo = best[2 * i + 1];
            } else {
                pm[i].rm_so = -1;
                pm[i].rm_eo = -1;
            }
        }
    }
    if (cur != cur_s)
        free(cur);
    if (best != best_s)
        free(best);
    return found ? 0 : REG_NOMATCH;
}

size_t regerror(int err, const regex_t *restrict re, char *restrict buf, size_t size)
{
    static const char *const msgs[] = {
        "Success", "No match", "Invalid regular expression", "Invalid collation character",
        "Invalid character class name", "Trailing backslash", "Invalid back reference",
        "Unmatched [ or [^", "Unmatched ( or \\(", "Unmatched \\{",
        "Invalid content of \\{\\}", "Invalid range end", "Out of memory",
        "Invalid preceding regular expression",
    };
    const char *m = err >= 0 && err < (int) (sizeof msgs / sizeof msgs[0]) ? msgs[err] : "Unknown error";
    size_t len = strlen(m) + 1;

    (void) re;
    if (size) {
        size_t k = len < size ? len : size;
        memcpy(buf, m, k - 1);
        buf[k - 1] = 0;
    }
    return len;
}
