/*
 * make - maintain program dependencies (POSIX make with common GNU extensions)
 *
 * Shared declarations. The program is split in:
 *   util.c    memory, string buffers, word lists, diagnostics
 *   var.c     macros: scopes, origins/precedence, environment export
 *   expand.c  macro expansion and the GNU functions
 *   read.c    makefile parser (rules, assignments, conditionals, include)
 *   rule.c    targets, pattern/suffix (inference) rules, built-in rules
 *   remake.c  dependency walk and recipe execution
 *   main.c    options, MAKEFLAGS, goals
 */
#ifndef MAKE_H
#define MAKE_H

#include <stddef.h>
#include <time.h>
#include <sys/types.h>

#if defined(__GNUC__)
#define NORETURN __attribute__((noreturn))
#define PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define NORETURN
#define PRINTF(a, b)
#endif

/* ---- util.c ---- */

struct buf {
    char *s;
    size_t len, cap;
};

struct loc {
    const char *file;           /* never freed */
    int line;
};

void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
const char *intern(const char *s);  /* permanent copy, for locations */

void buf_init(struct buf *b);
void buf_addn(struct buf *b, const char *s, size_t n);
void buf_adds(struct buf *b, const char *s);
void buf_addc(struct buf *b, char c);
void buf_addword(struct buf *b, const char *s, size_t n); /* space separated */
char *buf_take(struct buf *b);  /* returns the string, b is reset */
void buf_free(struct buf *b);

int is_ws(int c);
/* Next whitespace separated word of *p: start and length, NULL at the end */
const char *next_word(const char **p, size_t *len);
char *trim(const char *s);      /* leading/trailing whitespace removed (copy) */
char *collapse(const char *s);  /* $(strip): words joined by single spaces */

struct words {
    char **w;
    int n, cap;
};
void words_split(struct words *ws, const char *s);
void words_add(struct words *ws, const char *s);
void words_free(struct words *ws);

extern const char *progname;
extern int makelevel;
extern struct loc *cur_loc;     /* makefile position being read, or NULL */

void msg_prefix(void);          /* "make: " or "make[1]: " */
NORETURN void fatal(const struct loc *l, const char *fmt, ...) PRINTF(2, 3);
void error(const struct loc *l, const char *fmt, ...) PRINTF(2, 3);
void warning(const struct loc *l, const char *fmt, ...) PRINTF(2, 3);
NORETURN void die_exit(int status);

/* ---- var.c ---- */

enum origin {
    O_DEFAULT, O_ENV, O_FILE, O_ENV_OVERRIDE, O_CMDLINE, O_OVERRIDE, O_AUTOMATIC
};
enum flavor { F_RECURSIVE, F_SIMPLE };

struct var {
    char *name;
    char *value;
    enum origin origin;
    enum flavor flavor;
    int exported;               /* 1 export, -1 unexport, 0 default */
    int expanding;
    struct var *next;
};

/* A scope layers variables over the globals: target-specific variables,
   $(foreach) and $(call) arguments. A call frame hides the numeric
   variables of outer frames. */
struct scope {
    struct var *vars;
    struct scope *parent;
    int call_frame;
};

extern struct scope *cur_scope;
extern int env_overrides;       /* -e */
extern int export_all;

struct var *var_lookup(const char *name);
struct var *var_global(const char *name);
struct var *var_set(const char *name, const char *value, enum origin o, enum flavor f);
/* Assignment as read from a makefile: op is '=', ':', '?', '+' or '!' */
struct var *var_assign(const char *name, int op, const char *value, enum origin o);
struct var *scope_set(struct scope *sc, const char *name, const char *value, enum flavor f);
void scope_push(struct scope *sc);
void scope_pop(struct scope *sc);
void scope_free(struct scope *sc);
const char *origin_name(enum origin o);
void var_import_env(char **envp);
char **var_make_env(void);      /* environment for a recipe (malloc'd) */
void var_print_all(void);
void var_export(const char *name, int how);    /* export (1) / unexport (-1) */
/* Value of name expanded (recursive variables) or copied (simple) */
char *var_value(const char *name);

/* ---- expand.c ---- */

char *expand(const char *s);
char *expandn(const char *s, size_t n);
void expand_into(struct buf *out, const char *s, size_t n);
/* Matches '%' pattern pat against word w; on success *stem gets the stem */
int pattern_match(const char *pat, const char *w, size_t wlen, const char **stem, size_t *stemlen);
char *patsubst_word(const char *pat, const char *rep, const char *w, size_t wlen, int *matched);
char *run_shell_capture(const char *cmd, int *status);
/* Position of the matching closer for an opener at s[0], or NULL */
const char *find_close(const char *s);

/* Automatic variables of the recipe being expanded */
struct autovars {
    const char *at, *lt, *star, *pct;
    char *hat, *plus, *qmark, *bar;
};
extern struct autovars *cur_auto;

/* ---- rule.c ---- */

struct recipe {
    char **lines;
    int *linenos;
    int n, cap;
    struct loc loc;
};

struct file;
struct dep {
    struct file *file;
    struct dep *next;
};

struct tvar {                   /* target/pattern-specific assignment */
    char *name;
    char *value;
    int op;
    int override;
    int export;
    struct tvar *next;
};

struct dcrule {                 /* one body of a double-colon target */
    struct dep *deps;
    struct recipe *recipe;
    struct dcrule *next;
};

enum { S_NEW, S_RUNNING, S_DONE };

struct file {
    char *name;
    struct file *hnext;
    struct dep *deps;
    struct dep *oo;             /* order-only prerequisites */
    struct recipe *recipe;
    struct dcrule *dc;
    struct tvar *tvars;
    char *stem;                 /* $* */
    char *arch, *member;        /* lib.a(member.o) */
    unsigned is_target : 1, phony : 1, precious : 1, silent : 1, ignore : 1,
             double_colon : 1, implicit_tried : 1, stat_done : 1, oldfile : 1,
             secondary : 1, intermediate : 1, exists : 1, mentioned : 1;
    int state;
    int failed;
    int updated;                /* remade (or would be, with -n/-q/-t) */
    time_t mtime;               /* valid when exists */
    struct loc loc;             /* where its recipe was defined */
};

struct prule {                  /* pattern rule */
    char *target;
    struct words prereqs, oo;
    struct recipe *recipe;
    int in_use;
    struct prule *next;
};

struct patvar {                 /* pattern-specific variables */
    char *pattern;
    struct tvar *tvars;
    struct patvar *next;
};

extern struct prule *prules;
extern struct patvar *patvars;
extern struct words suffixes;
extern struct recipe *default_recipe;   /* .DEFAULT */
extern int silent_all, ignore_all, posix_mode, oneshell, delete_on_error;

struct file *file_lookup(const char *name);
struct file *file_get(const char *name);
void file_add_dep(struct file *f, struct file *d, int order_only);
time_t file_mtime(struct file *f);
void file_invalidate(struct file *f);
int file_exists_or_target(const char *name);
struct recipe *recipe_new(const struct loc *l);
void recipe_add(struct recipe *r, const char *line, int lineno);
void suffix_rule_set(const char *from, const char *to, struct recipe *r);
struct recipe *suffix_rule_get(const char *from, const char *to);
int is_suffix(const char *s);
/* Turns ".c.o" into from=".c" to=".o" if both are known suffixes */
int split_suffix_rule(const char *name, char **from, char **to);
void prule_add(const char *target, struct words *prereqs, struct words *oo, struct recipe *r);
int find_implicit(struct file *f, int depth);
void builtin_rules(void);
void builtin_vars(void);
void clear_builtin_rules(void);
void print_database(void);
struct file **file_all(int *n);

/* ---- read.c ---- */

int read_makefile(const char *name, int must_exist);
void read_buffer(const char *text, const char *fname);  /* $(eval) */
extern struct words include_dirs;
extern char *default_goal;

/* ---- remake.c ---- */

extern int dry_run, question, touch_mode, keep_going, ignore_errors, silent_mode,
           always_make, print_dirs;
extern int question_failed;
int build_goal(struct file *f);
int run_command(const char *cmd, int *status);
void install_signals(void);

#endif
