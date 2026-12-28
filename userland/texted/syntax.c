/* Syntax highlighting of C, shell and assembly: see syntax.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "syntax.h"

/* The line being read */
struct scan {
    const char *s;
    int n, i;
    unsigned char *cls;
};

/* ------------------------------------------------------------------ helpers */

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* Letters, digits, _ and whatever isn't ASCII */
static int is_word(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_' || (c & 0x80);
}

static int is_blank(int c)
{
    return c == ' ' || c == '\t';
}

/* The byte k places ahead, 0 past the end */
static int at(const struct scan *z, int k)
{
    return z->i + k < z->n ? (unsigned char) z->s[z->i + k] : 0;
}

/* The next k bytes are of class c */
static void take(struct scan *z, int k, enum hl_class c)
{
    if (k > z->n - z->i)
        k = z->n - z->i;
    if (z->cls != NULL)
        memset(z->cls + z->i, c, k);
    z->i += k;
}

static void take_blanks(struct scan *z)
{
    while (is_blank(at(z, 0)))
        take(z, 1, HL_NORMAL);
}

static int word_length(const struct scan *z)
{
    int k = 0;

    while (is_word(at(z, k)))
        k++;
    return k;
}

/* Is w, of k bytes, one of the words of list? They have a space on both sides */
static int in_list(const char *list, const char *w, int k)
{
    if (k == 0)
        return 0;
    for (const char *p = list; (p = strchr(p, ' ')) != NULL && p[1] != '\0'; p++)
        if (strncmp(p + 1, w, k) == 0 && p[1 + k] == ' ')
            return 1;
    return 0;
}

/* Up to and with the closing quote, which a backslash hides. 1 if it is there */
static int take_quoted(struct scan *z, char quote)
{
    while (z->i < z->n) {
        int c = at(z, 0);

        take(z, c == '\\' ? 2 : 1, HL_STRING);
        if (c == quote)
            return 1;
    }
    return 0;
}

/* Up to and with the end of a C comment. 1 if it is there */
static int take_comment(struct scan *z)
{
    while (z->i < z->n) {
        if (at(z, 0) == '*' && at(z, 1) == '/') {
            take(z, 2, HL_COMMENT);
            return 1;
        }
        take(z, 1, HL_COMMENT);
    }
    return 0;
}

static void take_number(struct scan *z)
{
    int hex = at(z, 0) == '0' && (at(z, 1) | 32) == 'x', k = 0;

    for (;;) {
        int c = at(z, k), e = at(z, k) | 32;

        if ((e == 'p' || (e == 'e' && !hex)) && (at(z, k + 1) == '+' || at(z, k + 1) == '-'))
            k += 2;
        else if (is_word(c) || c == '.')
            k++;
        else
            break;
    }
    take(z, k, HL_NUMBER);
}

/* Does the line end with a backslash that isn't itself after one? */
static int continues(const struct scan *z)
{
    int k = z->n;

    while (k > 0 && z->s[k - 1] == '\\')
        k--;
    return (z->n - k) & 1;
}

/* # and the directive after it, with the name of the file if it is #include */
static void take_directive(struct scan *z)
{
    const char *w;
    int k;

    take(z, 1, HL_PREPROC);
    take_blanks(z);
    w = z->s + z->i;
    k = word_length(z);
    take(z, k, HL_PREPROC);
    take_blanks(z);
    if (in_list(" include include_next import ", w, k) && at(z, 0) == '<') {
        while (z->i < z->n && at(z, 0) != '>')
            take(z, 1, HL_STRING);
        take(z, 1, HL_STRING);
    } else if (in_list(" define undef ifdef ifndef ", w, k)) {
        take(z, word_length(z), HL_NAME);
    }
}

/* ------------------------------------------------------------------ C */

enum { C_COMMENT = 1, C_LINE_COMMENT, C_STRING, C_DIRECTIVE };

static const char c_keywords[] =
    " auto break case const continue default do else enum extern for goto if inline register restrict return"
    " sizeof static struct switch typedef union volatile while _Alignas _Alignof _Atomic _Generic _Noreturn"
    " _Static_assert _Thread_local asm __asm__ typeof __typeof__ __attribute__ __inline__ __volatile__"
    " __extension__ __thread static_assert alignas alignof ";
static const char c_types[] =
    " void char short int long float double signed unsigned _Bool bool _Complex FILE DIR va_list ";
static const char c_constants[] = " NULL true false EOF stdin stdout stderr ";

static struct hl_state c_line(struct scan *z, struct hl_state st)
{
    unsigned mode = st.mode;
    int first = 1, tag = 0;

    st.mode = 0;
    if (mode == C_COMMENT && !take_comment(z)) {
        st.mode = C_COMMENT;
        return st;
    }
    if (mode == C_LINE_COMMENT) {
        take(z, z->n, HL_COMMENT);
        st.mode = continues(z) ? C_LINE_COMMENT : 0;
        return st;
    }
    if (mode == C_STRING && !take_quoted(z, '"')) {
        st.mode = continues(z) ? C_STRING : 0;
        return st;
    }
    if (mode == C_DIRECTIVE)
        first = 0;
    while (z->i < z->n) {
        int c = at(z, 0);

        if (is_blank(c)) {
            take(z, 1, HL_NORMAL);
            continue;
        }
        if (c == '/' && at(z, 1) == '*') {
            take(z, 2, HL_COMMENT);
            if (!take_comment(z)) {
                st.mode = C_COMMENT;
                return st;
            }
            continue;
        }
        if (c == '/' && at(z, 1) == '/') {
            take(z, z->n, HL_COMMENT);
            st.mode = continues(z) ? C_LINE_COMMENT : 0;
            return st;
        }
        if (c == '#' && first) {
            take_directive(z);
            mode = C_DIRECTIVE;
        } else if (c == '"' || c == '\'') {
            take(z, 1, HL_STRING);
            if (!take_quoted(z, (char) c) && c == '"' && continues(z)) {
                st.mode = C_STRING;
                return st;
            }
        } else if (is_digit(c) || (c == '.' && is_digit(at(z, 1)))) {
            take_number(z);
        } else if (is_word(c)) {
            const char *w = z->s + z->i;
            int k = word_length(z), was_tag = tag;

            tag = in_list(" struct union enum ", w, k);
            if (in_list(c_keywords, w, k))
                take(z, k, HL_KEYWORD);
            else if (was_tag || in_list(c_types, w, k) || (k > 2 && w[k - 2] == '_' && w[k - 1] == 't'))
                take(z, k, HL_TYPE);
            else if (in_list(c_constants, w, k))
                take(z, k, HL_NUMBER);
            else if (first && at(z, k) == ':')
                take(z, k, HL_LABEL);
            else
                take(z, k, HL_NORMAL);
        } else {
            take(z, 1, HL_NORMAL);
            tag = 0;
        }
        first = 0;
    }
    if (mode == C_DIRECTIVE && continues(z))
        st.mode = C_DIRECTIVE;
    return st;
}

/* ------------------------------------------------------------------ shell */

/*
 * What the text is inside of, innermost in the lowest bits of the mode: strings
 * have commands in them, which have strings... Past ten levels the outermost ones
 * are forgotten.
 */
enum { IN_SINGLE = 1, IN_DOUBLE, IN_PAREN, IN_BRACE, IN_TICKS, IN_CASE, IN_ARITH };
#define LEVEL_BITS  3
#define LEVELS      0x3FFFFFFFu
#define TOP(mode)   ((mode) & 7)
#define SH_CONT     0x40000000u     /* the line goes on with the command of the one before */
#define SH_PATTERN  0x80000000u     /* innermost case: a pattern comes next, not a command */

/* struct hl_state.here: hash of the word that ends it, and */
#define HERE        1u
#define HERE_TABS   2u              /* <<- */
#define HERE_QUOTED 4u              /* nothing is expanded */
#define HERE_WAIT   8u              /* its text starts after the next line: this one goes on */
#define HERE_HASH   (~15u)

static const char sh_keywords[] =
    " if then else elif fi for while until do done case esac in select function time { } ! [[ ]] ";
/* After these there is another command */
static const char sh_before_command[] = " if then else elif while until do time { ! ";
static const char sh_builtins[] =
    " . : [ alias bg break cd command continue declare dirs echo eval exec exit export false fg getopts hash"
    " jobs kill let local popd printf pushd pwd read readonly return set shift shopt source test times trap"
    " true type typeset ulimit umask unalias unset wait ";
static const char sh_declare[] = " export local readonly declare typeset alias ";

static void sh_push(unsigned *mode, unsigned level)
{
    *mode = (*mode & ~LEVELS) | (((*mode << LEVEL_BITS) | level) & LEVELS);
}

static void sh_pop(unsigned *mode)
{
    *mode = (*mode & ~LEVELS) | ((*mode & LEVELS) >> LEVEL_BITS);
}

static unsigned sh_hash(unsigned h, int c)
{
    return (h ^ (unsigned) c) * 16777619u;
}

/* What follows a $. command: set if it is the start of one */
static void sh_dollar(struct scan *z, unsigned *mode, int *command, enum hl_class around)
{
    int c = at(z, 1), k = 1;

    if (c == '(' && at(z, 2) == '(') {
        take(z, 3, HL_NORMAL);
        sh_push(mode, IN_ARITH);
        sh_push(mode, IN_ARITH);
    } else if (c == '(') {
        take(z, 2, HL_NORMAL);
        sh_push(mode, IN_PAREN);
        *command = 1;
    } else if (c == '{') {
        take(z, 2, HL_NAME);
        /* ${#name} and ${#}: not the operator */
        if (at(z, 0) == '#')
            take(z, 1, HL_NAME);
        sh_push(mode, IN_BRACE);
    } else if (c == '\'' && around == HL_NORMAL) {
        take(z, 2, HL_STRING);
        if (!take_quoted(z, '\''))
            sh_push(mode, IN_SINGLE);
    } else if (is_word(c) && !is_digit(c) && !(c & 0x80)) {
        while (is_word(at(z, k)) && !(at(z, k) & 0x80))
            k++;
        take(z, k, HL_NAME);
    } else if (c != 0 && strchr("@*#?-$!0123456789", c) != NULL) {
        take(z, 2, HL_NAME);
    } else {
        take(z, 1, around);
    }
}

/*
 * A line of a here-document. 1 if it was the one that ends it; the end of the
 * command around, `...` or $(...), may be on the same line and isn't taken.
 */
static int sh_here_line(struct scan *z, unsigned here, unsigned top)
{
    int close = top == IN_TICKS ? '`' : top == IN_PAREN ? ')' : -1;

    unsigned h = 2166136261u;
    int from = 0;

    if (here & HERE_TABS)
        while (from < z->n && z->s[from] == '\t')
            from++;
    for (int k = from; k <= z->n; k++) {
        if ((k == z->n || z->s[k] == close) && (h & HERE_HASH) == (here & HERE_HASH)) {
            take(z, k, HL_LABEL);
            return 1;
        }
        if (k < z->n)
            h = sh_hash(h, (unsigned char) z->s[k]);
    }
    while (z->i < z->n) {
        int c = at(z, 0);

        if ((here & HERE_QUOTED) || (c != '\\' && c != '$')) {
            take(z, 1, HL_STRING);
        } else if (c == '\\') {
            take(z, 2, HL_STRING);
        } else if (at(z, 1) == '{') {
            while (z->i < z->n && at(z, 0) != '}')
                take(z, 1, HL_NAME);
            take(z, 1, HL_NAME);
        } else if (at(z, 1) == '(') {
            take(z, 1, HL_STRING);
        } else {
            unsigned mode = 0;
            int command = 0;

            sh_dollar(z, &mode, &command, HL_STRING);
        }
    }
    return 0;
}

/* << and the word after it */
static unsigned sh_here_start(struct scan *z)
{
    unsigned h = 2166136261u, flags = HERE;
    int c, quote = 0;

    take(z, 2, HL_NORMAL);
    if (at(z, 0) == '-') {
        take(z, 1, HL_NORMAL);
        flags |= HERE_TABS;
    }
    take_blanks(z);
    while ((c = at(z, 0)) != 0 && (quote || strchr(" \t;|&<>()", c) == NULL)) {
        if (quote ? c == quote : c == '\'' || c == '"') {
            quote = quote ? 0 : c;
            flags |= HERE_QUOTED;
        } else if (c == '\\' && quote != '\'') {
            flags |= HERE_QUOTED;
        } else {
            h = sh_hash(h, c);
        }
        take(z, 1, HL_LABEL);
    }
    return (h & HERE_HASH) | flags;
}

static int sh_ends_word(int c)
{
    return c == 0 || strchr(" \t;|&<>()\"'`$\\", c) != NULL;
}

static struct hl_state sh_line(struct scan *z, struct hl_state st)
{
    unsigned mode = st.mode & ~SH_CONT, here = 0;
    int command = !(st.mode & SH_CONT);     /* the next word is one */
    int start = 1;                          /* at the start of a word */
    int target = 0;                         /* the next word is the file of a redirection */
    int declare = 0;                        /* in the arguments of export, local... */
    int loop = 0;                           /* after for or case: "in" may come */
    int function = 0;                       /* after "function" */
    int comment = 0;

    if (st.here & HERE_WAIT) {
        here = st.here & ~HERE_WAIT;
    } else if (st.here) {
        if (!sh_here_line(z, st.here, TOP(mode)))
            return st;
        command = 0;
    }
    while (z->i < z->n) {
        unsigned top = TOP(mode);
        int c = at(z, 0), pattern = top == IN_CASE && (mode & SH_PATTERN);
        const char *w = z->s + z->i;
        int k;

        if (top == IN_SINGLE) {
            take(z, 1, HL_STRING);
            if (c == '\'')
                sh_pop(&mode);
            continue;
        }
        if (top == IN_DOUBLE) {
            if (c == '$') {
                sh_dollar(z, &mode, &command, HL_STRING);
            } else if (c == '`') {
                take(z, 1, HL_NORMAL);
                sh_push(&mode, IN_TICKS);
                command = 1;
            } else {
                take(z, c == '\\' ? 2 : 1, HL_STRING);
                if (c == '"')
                    sh_pop(&mode);
            }
            start = TOP(mode) == IN_PAREN || TOP(mode) == IN_TICKS;
            continue;
        }
        if (c == '\\') {
            take(z, 2, HL_NORMAL);
            command = command && !start;
            start = 0;
            continue;
        }
        if (top == IN_BRACE || top == IN_ARITH) {
            if (c == '$') {
                sh_dollar(z, &mode, &command, HL_NAME);
                start = 1;
            } else if (c == '"' || (c == '\'' && top == IN_BRACE && TOP(mode >> LEVEL_BITS) != IN_DOUBLE)) {
                take(z, 1, HL_STRING);
                sh_push(&mode, c == '"' ? IN_DOUBLE : IN_SINGLE);
            } else if (top == IN_BRACE) {
                take(z, 1, HL_NAME);
                if (c == '}') {
                    sh_pop(&mode);
                    start = 0;
                }
            } else if (is_digit(c)) {
                take_number(z);
            } else if (is_word(c)) {
                take(z, word_length(z), HL_NAME);
            } else {
                take(z, 1, HL_NORMAL);
                if (c == '(')
                    sh_push(&mode, IN_ARITH);
                if (c == ')') {
                    sh_pop(&mode);
                    start = 0;
                }
            }
            continue;
        }

        /* Commands */
        if (is_blank(c)) {
            take(z, 1, HL_NORMAL);
            start = 1;
        } else if (c == '#' && start) {
            take(z, z->n, HL_COMMENT);
            comment = 1;
        } else if (c == '`') {
            take(z, 1, HL_NORMAL);
            if (top == IN_TICKS)
                sh_pop(&mode);
            else
                sh_push(&mode, IN_TICKS);
            command = start = top != IN_TICKS;
        } else if (c == ';' || c == '|' || c == '&') {
            if (top == IN_CASE && c == ';' && (at(z, 1) == ';' || at(z, 1) == '&')) {
                take(z, 1, HL_NORMAL);
                mode |= SH_PATTERN;
            }
            take(z, 1, HL_NORMAL);
            command = start = 1;
            target = declare = loop = 0;
        } else if (c == '(') {
            if (!pattern && command && start && at(z, 1) == '(') {
                take(z, 1, HL_NORMAL);
                sh_push(&mode, IN_ARITH);
                sh_push(&mode, IN_ARITH);
            } else if (!pattern) {
                sh_push(&mode, IN_PAREN);
                command = start;        /* a=(1 2): not a command */
            }
            take(z, 1, HL_NORMAL);
            start = 1;
        } else if (c == ')') {
            take(z, 1, HL_NORMAL);
            if (pattern)
                mode &= ~SH_PATTERN;
            else if (top == IN_PAREN)
                sh_pop(&mode);
            command = start = pattern;
        } else if (c == '<' && at(z, 1) == '<' && at(z, 2) != '<') {
            here = sh_here_start(z);
            start = 1;
        } else if (c == '<' || c == '>') {
            k = 1;
            while (at(z, k) == c || at(z, k) == '&' || at(z, k) == '|')
                k++;
            take(z, k, HL_NORMAL);
            target = start = 1;
        } else {
            /* A word, or a piece of one */
            int name = start && !target && !pattern;
            int was_command = command && name;

            if (start && !target)
                command = 0;
            if (start)
                target = 0;
            start = 0;
            if (c == '\'' || c == '"') {
                take(z, 1, HL_STRING);
                sh_push(&mode, c == '"' ? IN_DOUBLE : IN_SINGLE);
                continue;
            }
            if (c == '$') {
                sh_dollar(z, &mode, &command, HL_NORMAL);
                start = TOP(mode) == IN_PAREN && z->s[z->i - 1] == '(';
                continue;
            }
            for (k = 0; !sh_ends_word(at(z, k)); k++)
                ;
            if (pattern && k == 4 && strncmp(w, "esac", 4) == 0) {
                take(z, k, HL_KEYWORD);
                mode &= ~SH_PATTERN;
                sh_pop(&mode);
            } else if (function && name) {
                take(z, k, HL_LABEL);
                function = 0;
                command = 1;
            } else if (loop && name && k == 2 && strncmp(w, "in", 2) == 0) {
                take(z, k, HL_KEYWORD);
                if (loop == 2)
                    mode |= SH_PATTERN;
                loop = 0;
            } else if ((was_command || (declare && name)) && is_word(c) && !is_digit(c)) {
                int v = word_length(z), next = v, paren = k;

                while (is_blank(at(z, paren)))
                    paren++;
                if (at(z, next) == '[')
                    while (next < k && at(z, next++) != ']')
                        ;
                if (at(z, next) == '+')
                    next++;
                if (at(z, next) == '=') {
                    /* The value is a piece of the same word */
                    take(z, v, HL_NAME);
                    take(z, next + 1 - v, HL_NORMAL);
                    command = was_command;
                } else if (was_command && at(z, paren) == '(' && at(z, paren + 1) == ')') {
                    take(z, k, HL_LABEL);
                    take(z, paren + 2 - k, HL_NORMAL);
                    command = start = 1;
                } else if (was_command && in_list(sh_keywords, w, k)) {
                    take(z, k, HL_KEYWORD);
                    command = in_list(sh_before_command, w, k);
                    loop = in_list(" for select ", w, k) ? 1 : in_list(" case ", w, k) ? 2 : 0;
                    function = in_list(" function ", w, k);
                    if (loop == 2) {
                        mode &= ~SH_PATTERN;
                        sh_push(&mode, IN_CASE);
                    } else if (top == IN_CASE && in_list(" esac ", w, k)) {
                        sh_pop(&mode);
                    }
                } else if (was_command && in_list(sh_builtins, w, k)) {
                    take(z, k, HL_TYPE);
                    declare = in_list(sh_declare, w, k);
                } else {
                    take(z, k, HL_NORMAL);
                }
            } else if (was_command && in_list(sh_keywords, w, k)) {
                take(z, k, HL_KEYWORD);
                command = in_list(sh_before_command, w, k);
            } else if (was_command && in_list(sh_builtins, w, k)) {
                take(z, k, HL_TYPE);
            } else {
                int digits = 0;

                while (is_digit(at(z, digits)))
                    digits++;
                if (at(z, k) == '<' || at(z, k) == '>')
                    digits = 0;         /* 2>file */
                take(z, k, name && k == 1 && c == ']' ? HL_TYPE :     /* of [ */
                           name && k > 0 && digits == k ? HL_NUMBER : HL_NORMAL);
            }
        }
    }
    if (!comment && TOP(mode) != IN_SINGLE && continues(z)) {
        if (!command)
            mode |= SH_CONT;
        if (here)
            here |= HERE_WAIT;
    }
    st.mode = mode;
    st.here = here;
    return st;
}

/* ------------------------------------------------------------------ assembly */

enum { ASM_COMMENT = 1 };

static const char asm_cpp[] =
    " include include_next define undef if ifdef ifndef elif else endif error warning pragma line ";
/* After these there is the instruction */
static const char asm_prefixes[] = " rep repe repz repne repnz lock cs ds es fs gs ss data16 addr32 ";
static const char asm_registers[] =
    " eax ebx ecx edx esi edi ebp esp ax bx cx dx si di bp sp al ah bl bh cl ch dl dh cs ds es fs gs ss"
    " rax rbx rcx rdx rsi rdi rbp rsp rip eip ip flags eflags sil dil bpl spl st ";
static const char asm_sizes[] = " byte word dword qword tword oword ptr near far short offset strict rel ";
static const char nasm_data[] =
    " db dw dd dq dt do resb resw resd resq rest equ times incbin istruc struc ";
static const char nasm_directives[] =
    " section segment global extern bits org align alignb default use16 use32 use64 absolute common cpu"
    " endstruc iend at static ";

static int asm_register(const char *w, int k)
{
    static const char *numbered[] = { "xmm", "ymm", "mm", "st", "cr", "dr", "r" };

    if (in_list(asm_registers, w, k))
        return 1;
    for (unsigned j = 0; j < sizeof(numbered) / sizeof(numbered[0]); j++) {
        int len = (int) strlen(numbered[j]), d = len;

        if (k <= len || strncmp(w, numbered[j], len) != 0)
            continue;
        while (d < k && is_digit(w[d]))
            d++;
        if (d > len && d - len <= 2 && (d == k || (numbered[j][0] == 'r' && d + 1 == k && strchr("dwb", w[d]))))
            return 1;
    }
    return 0;
}

static struct hl_state asm_line(struct scan *z, struct hl_state st, int nasm)
{
    int statement = 1, first = 1;       /* an instruction, a directive or a label comes next */

    if (st.mode == ASM_COMMENT && !take_comment(z))
        return st;
    st.mode = 0;
    while (z->i < z->n) {
        int c = at(z, 0), k;

        if (is_blank(c)) {
            take(z, 1, HL_NORMAL);
            continue;
        }
        if (!nasm && c == '/' && at(z, 1) == '*') {
            take(z, 2, HL_COMMENT);
            if (!take_comment(z)) {
                st.mode = ASM_COMMENT;
                return st;
            }
            continue;
        }
        if (nasm ? c == ';' : c == '#' || (c == '/' && at(z, 1) == '/')) {
            const char *w = z->s + z->i + 1;

            z->i++;
            k = word_length(z);
            z->i--;
            if (c == '#' && first && in_list(asm_cpp, w, k)) {
                take_directive(z);
                statement = first = 0;
                continue;
            }
            take(z, z->n, HL_COMMENT);
            break;
        }
        first = 0;
        if (c == ';') {
            take(z, 1, HL_NORMAL);
            statement = 1;
        } else if (c == '"' || (nasm && (c == '\'' || c == '`'))) {
            take(z, 1, HL_STRING);
            if (nasm && c != '`') {
                /* No escapes in these */
                while (z->i < z->n && at(z, 0) != c)
                    take(z, 1, HL_STRING);
                take(z, 1, HL_STRING);
            } else {
                take_quoted(z, (char) c);
            }
        } else if (c == '\'') {
            /* 'a or 'a' */
            k = at(z, 1) == '\\' ? 3 : 2;
            take(z, at(z, k) == '\'' ? k + 1 : k, HL_STRING);
        } else if (c == '%') {
            if (nasm && statement && is_word(at(z, 1)) && !is_digit(at(z, 1))) {
                take(z, 1, HL_PREPROC);
                take(z, word_length(z), HL_PREPROC);
                statement = 0;
            } else {
                take(z, at(z, 1) == '%' ? 2 : 1, HL_NAME);
                take(z, word_length(z), HL_NAME);
            }
        } else if (c == '\\' || (c == '$' && is_digit(at(z, at(z, 1) == '-' ? 2 : 1)))) {
            take(z, c == '$' && at(z, 1) == '-' ? 2 : 1, c == '$' ? HL_NUMBER : HL_NAME);
            take(z, word_length(z), c == '$' ? HL_NUMBER : HL_NAME);
        } else if (is_word(c) || (c == '.' && is_word(at(z, 1)))) {
            const char *w = z->s + z->i;
            char low[16];
            int next, v;

            for (k = 0; is_word(at(z, k)) || at(z, k) == '.' || at(z, k) == '$' || at(z, k) == '@'; k++)
                ;
            /* In lower case, for the tables; longer words aren't in them */
            v = k < (int) sizeof(low) ? k : 0;
            for (int j = 0; j < v; j++)
                low[j] = (char) (w[j] >= 'A' && w[j] <= 'Z' ? w[j] + 32 : w[j]);
            for (next = k; is_blank(at(z, next)); next++)
                ;
            if (statement && at(z, k) == ':') {
                take(z, k + 1, HL_LABEL);
            } else if (statement && !nasm && at(z, next) == '=') {
                take(z, k, HL_LABEL);
                statement = 0;
            } else if (is_digit(c)) {
                take_number(z);
                statement = 0;
            } else if (nasm && in_list(nasm_data, low, v)) {
                take(z, k, HL_PREPROC);
                statement = 0;
            } else if (statement && (c == '.' || (nasm && in_list(nasm_directives, low, v)))) {
                take(z, k, HL_PREPROC);
                statement = 0;
            } else if (statement) {
                char data[8];
                int d = 0;

                while (d < 7 && is_word(at(z, next + d))) {
                    data[d] = (char) (at(z, next + d) | 32);
                    d++;
                }
                if (nasm && in_list(nasm_data, data, d)) {
                    take(z, k, HL_LABEL);       /* name db 1 */
                } else {
                    take(z, k, HL_KEYWORD);
                    statement = in_list(asm_prefixes, low, v);
                }
            } else {
                take(z, k, asm_register(low, v) ? HL_NAME : nasm && in_list(asm_sizes, low, v) ? HL_TYPE : HL_NORMAL);
            }
        } else {
            take(z, 1, HL_NORMAL);
        }
    }
    return st;
}

/* ------------------------------------------------------------------ languages */

const char *hl_lang_name(enum hl_lang lang)
{
    static const char *names[LANG_COUNT] = { "Text", "C", "Shell", "Assembly", "Assembly (NASM)" };

    return names[lang];
}

enum hl_lang hl_detect(const char *path, const char *first, int n)
{
    if (path != NULL) {
        const char *base = strrchr(path, '/'), *dot;

        base = base ? base + 1 : path;
        dot = strrchr(base, '.');
        if (dot != NULL && dot[1] != '\0') {
            int k = (int) strlen(dot + 1);

            if (in_list(" c h ", dot + 1, k))
                return LANG_C;
            if (in_list(" s S ", dot + 1, k))
                return LANG_ASM;
            if (in_list(" asm nasm ", dot + 1, k))
                return LANG_NASM;
            if (in_list(" sh bash ash ksh ", dot + 1, k))
                return LANG_SH;
        }
        if (strncmp(base, "rc.", 3) == 0)
            return LANG_SH;
        if (*base == '.')
            base++;
        if (in_list(" rc profile shrc bashrc bash_profile bash_login bash_logout xinitrc xsession ", base,
                    (int) strlen(base)))
            return LANG_SH;
    }
    /* #!/bin/sh, #!/usr/bin/env sh */
    if (n > 2 && first[0] == '#' && first[1] == '!') {
        int i = 2;

        while (i < n) {
            int from, base;

            while (i < n && is_blank(first[i]))
                i++;
            for (from = base = i; i < n && !is_blank(first[i]); i++)
                if (first[i] == '/')
                    base = i + 1;
            if (in_list(" sh bash ash dash ksh butosh ", first + base, i - base))
                return LANG_SH;
            if (first[from] != '-' && !in_list(" env ", first + base, i - base))
                break;
        }
    }
    return LANG_NONE;
}

struct hl_state hl_line(enum hl_lang lang, struct hl_state st, const char *s, int n, unsigned char *cls)
{
    struct scan z = { s, n, 0, cls };

    switch (lang) {
    case LANG_C:
        return c_line(&z, st);
    case LANG_SH:
        return sh_line(&z, st);
    case LANG_ASM:
    case LANG_NASM:
        return asm_line(&z, st, lang == LANG_NASM);
    default:
        take(&z, n, HL_NORMAL);
        return st;
    }
}

/* ------------------------------------------------------------------ self-test */

/*
 * A text and, below each of its lines, the classes expected: a letter for each
 * byte, or a space for normal.
 */
static int check(enum hl_lang lang, const char *const *lines)
{
    static const char letters[] = " csnktpvl";
    struct hl_state st = { 0, 0 };
    int bad = 0;

    for (; lines[0] != NULL; lines += 2) {
        int n = (int) strlen(lines[0]), m = (int) strlen(lines[1]);
        unsigned char *cls = malloc(n + 1);
        char *got = malloc(n + 1);

        if (cls == NULL || got == NULL)
            exit(1);
        memset(cls, 0xFF, n);
        st = hl_line(lang, st, lines[0], n, cls);
        got[n] = '\0';
        for (int i = 0; i < n; i++)
            got[i] = cls[i] < HL_CLASSES ? letters[cls[i]] : '?';
        for (int i = n; i > m && got[i - 1] == ' '; i--)
            got[i - 1] = '\0';
        if (strcmp(got, lines[1]) != 0) {
            printf("FAIL %s:\n  %s\n  %s (got)\n  %s\n", hl_lang_name(lang), lines[0], got, lines[1]);
            bad = 1;
        }
        free(cls);
        free(got);
    }
    return bad;
}

int hl_self_test(void)
{
    static const char *const c[] = {
        "#include <stdio.h> /* a",
        "pppppppp sssssssss cccc",
        "   b */ int x = 0x1F;",
        "ccccccc ttt     nnnn",
        "static struct foo *p = \"a\\\"b\" + 'c'; // d",
        "kkkkkk kkkkkk ttt      ssssss   sss  cccc",
        "#define A(x) \\",
        "ppppppp v",
        "    # x 1e-3",
        "        nnnn",
        "out: return size_t(NULL);",
        "lll  kkkkkk tttttt nnnn",
        "s = \"one \\",
        "    ssssss",
        "two\" if",
        "ssss kk",
        "// go on \\",
        "cccccccccc",
        "int",
        "ccc",
        "int",
        "ttt",
        NULL
    };
    static const char *const sh[] = {
        "#!/bin/sh",
        "ccccccccc",
        "if [ \"$x\" = a#b ]; then # c",
        "kk t svvs       t  kkkk ccc",
        "  A=1 B=\"$(echo \"in $A\")\" cmd if 2",
        "  v   v s  tttt ssssvvs s        n",
        "case $1 in",
        "kkkk vv kk",
        "  if|b) echo done;;",
        "        tttt",
        "  *) x=$((1 << y));;",
        "     v    n    v",
        "esac; fi",
        "kkkk  kk",
        "run() { cat <<-'EOF' | wc; }",
        "lll   k        lllll       k",
        "a $b",
        "ssss",
        "\tEOF",
        "llll",
        "cat << E",
        "       l",
        "a $b ${c}s",
        "ssvvsvvvvs",
        "E",
        "l",
        "echo 'one",
        "tttt ssss",
        "if' ${a:-\"b\"} `cd`",
        "sss vvvvvsssv  tt",
        "echo a \\",
        "tttt",
        "  if > if; if",
        "           kk",
        "x=`cat 2>&1 <<E \\",
        "v             l",
        "  | wc",
        "",
        "if",
        "ss",
        "E`; if",
        "l   kk",
        "export P=1; for i in 1 2; do",
        "tttttt v    kkk   kk n n  kk",
        "done",
        "kkkk",
        "x=$(case a in a) echo;; esac); if",
        "v   kkkk   kk    tttt   kkkk   kk",
        NULL
    };
    static const char *const gas[] = {
        "#include \"a.h\"",
        "pppppppp sssss",
        "# include it",
        "cccccccccccc",
        ".globl main /* a",
        "pppppp      cccc",
        "b */ main: movl $0x10, 4(%eax) # c",
        "cccc lllll kkkk nnnnn  n vvvv  ccc",
        "  rep; stosb; .ascii \"a;b\"",
        "  kkk  kkkkk  pppppp sssss",
        "1:  lock incl \\reg ; jmp 1b",
        "ll  kkkk kkkk vvvv   kkk nn",
        "N = 'a + 2",
        "l   ss   n",
        "ret $-14",
        "kkk nnnn",
        "    movb $'\\n', %al",
        "    kkkk  ssss  vvv",
        NULL
    };
    static const char *const nasm[] = {
        "%define N 10h ; c",
        "ppppppp   nnn ccc",
        "section .text",
        "ppppppp",
        "msg db 'it\\', 0",
        "lll pp sssss  n",
        "go: mov EAX, dword [ebx+N]",
        "lll kkk vvv  ttttt  vvv",
        "  times 4 db 0",
        "  ppppp n pp n",
        NULL
    };
    int bad = check(LANG_C, c);

    bad |= check(LANG_SH, sh);
    bad |= check(LANG_ASM, gas);
    bad |= check(LANG_NASM, nasm);
    if (hl_detect("/src/main.c", "", 0) != LANG_C || hl_detect("isr.S", "", 0) != LANG_ASM ||
        hl_detect("boot.asm", "", 0) != LANG_NASM || hl_detect("/etc/rc", "", 0) != LANG_SH ||
        hl_detect("/root/.profile", "", 0) != LANG_SH || hl_detect("notes.txt", "", 0) != LANG_NONE ||
        hl_detect("a.d/run", "#!/usr/bin/env -S sh -e", 23) != LANG_SH ||
        hl_detect(NULL, "#!/bin/sh", 9) != LANG_SH || hl_detect("x", "#!/usr/sbin/accounts sh", 23) != LANG_NONE) {
        printf("FAIL hl_detect\n");
        bad = 1;
    }
    return bad;
}
