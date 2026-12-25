/*
 * butosh: the POSIX shell of butos (/bin/sh, /bin/butosh).
 *
 * Structure:
 *   input.c     input sources (strings, files, the interactive line editor)
 *   parse.c     lexer and recursive descent parser -> syntax tree (arena allocated)
 *   expand.c    word expansion: parameters, command substitution, arithmetic,
 *               field splitting, pathname expansion, quote removal
 *   arith.c     $((...)) evaluator
 *   exec.c      tree evaluation, redirections, command search
 *   jobs.c      job table, job control, waiting
 *   vars.c      variables, positional parameters, functions, aliases
 *   trap.c      signals and traps
 *   builtins.c  most builtins; bltin_test.c (test, [), bltin_printf.c (printf, echo)
 *   lineedit.c  interactive line editing, history, completion, prompt
 *   output.c    buffered output to fd 1 and 2, error reporting
 *   main.c      options, startup files, main loop
 */
#ifndef SH_H
#define SH_H

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <setjmp.h>
#include <sys/types.h>

#define SH_NAME "sh"

/* ------------------------------------------------------------------ memory */

void *xmalloc(size_t n);
void *xzalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

/* Region allocator: a syntax tree lives in one arena, freed at once */
struct arena;
struct arena *arena_new(void);
void arena_free(struct arena *a);
void *aalloc(struct arena *a, size_t n);
char *astrdup(struct arena *a, const char *s);
char *astrndup(struct arena *a, const char *s, size_t n);

/* Growable string */
struct str {
    char *s;
    size_t len, cap;
};
void str_init(struct str *s);
void str_addc(struct str *s, int c);
void str_addn(struct str *s, const char *p, size_t n);
void str_adds(struct str *s, const char *p);
void str_fmt(struct str *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
char *str_cstr(struct str *s);       /* NUL terminated view, keeps ownership */
char *str_release(struct str *s);    /* NUL terminated, caller frees */
void str_free(struct str *s);

/* Growable argv-like array of malloc'd strings */
struct strv {
    char **v;
    int n, cap;
};
void strv_init(struct strv *v);
void strv_add(struct strv *v, char *s);      /* takes ownership */
char **strv_finish(struct strv *v);          /* NULL terminated */
void strv_free(struct strv *v);
void free_argv(char **v);

/* ------------------------------------------------------------------ output */

struct outbuf {
    int fd;
    int len;
    char buf[1024];
};
extern struct outbuf out1, out2;
void outc(struct outbuf *o, int c);
void outs(struct outbuf *o, const char *s);
void outn(struct outbuf *o, const char *s, size_t n);
void outfmt(struct outbuf *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void voutfmt(struct outbuf *o, const char *fmt, va_list ap);
int outflush(struct outbuf *o);
void flushall(void);
void outquoted(struct outbuf *o, const char *s);   /* single-quoted if needed */

/* Error message "sh: ...", or "script: line N: ..." */
void sh_warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Prints the error and aborts the current command (see sh_abort) */
void sh_error(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));

/* ------------------------------------------------------------------ syntax tree */

enum ntype {
    N_CMD,          /* simple command */
    N_PIPE,         /* pipeline of 2+ commands */
    N_AND, N_OR, N_SEQ,
    N_BG,           /* left & */
    N_NOT,          /* ! left */
    N_SUBSHELL,     /* ( left ) */
    N_GROUP,        /* { left; } */
    N_IF, N_WHILE, N_UNTIL, N_FOR, N_CASE,
    N_FUNC,         /* name () body */
};

enum rtype {
    R_IN,           /* <  */
    R_OUT,          /* >  */
    R_CLOBBER,      /* >| */
    R_APPEND,       /* >> */
    R_RDWR,         /* <> */
    R_DUPIN,        /* <& */
    R_DUPOUT,       /* >& */
    R_HEREDOC,      /* << and <<- */
};

struct redir {
    struct redir *next;
    int type;
    int fd;
    char *word;         /* target (raw word) or here-doc delimiter */
    char *body;         /* here-doc body (raw) */
    int expand;         /* here-doc delimiter was unquoted */
    int strip;          /* <<- */
};

struct caseitem {
    struct caseitem *next;
    char **pats;
    int npats;
    struct node *body;
    int fallthrough;    /* ;& */
};

struct node {
    int type;
    int lineno;
    struct redir *redirs;
    union {
        struct {
            char **words;
            int nwords;
            char **assigns;
            int nassigns;
        } cmd;
        struct {
            struct node **cmds;
            int n;
        } pipe;
        struct {
            struct node *left, *right;
        } bin;
        struct {
            struct node *cond, *then, *els;
        } nif;
        struct {
            struct node *cond, *body;
        } loop;
        struct {
            char *var;
            char **words;
            int nwords;
            int has_in;
            struct node *body;
        } nfor;
        struct {
            char *word;
            struct caseitem *items;
        } ncase;
        struct {
            char *name;
            struct node *body;
        } func;
    };
};

/* Deparses a tree (job names, type, set -x of compound commands) */
void node_text(struct node *n, struct str *out);
struct node *node_copy(struct arena *a, struct node *n);

/* ------------------------------------------------------------------ input and parser */

enum { SRC_STRING, SRC_FD, SRC_TTY, SRC_ALIAS };

struct alias;

struct source {
    int type;
    const char *s;          /* string, alias text or current tty line */
    size_t len, pos;
    char *owned;            /* tty line buffer */
    int fd;                 /* SRC_FD */
    char *buf;
    size_t bpos, blen;
    int unbuffered;         /* read 1 byte at a time (stdin shared with commands) */
    int unget[4];
    int nunget;
    int eof;
    int lineno;
    struct alias *alias;    /* SRC_ALIAS: busy alias */
    struct source *prev;
};

struct parser {
    struct source *src;
    struct arena *arena;
    struct str *record;         /* copy of the consumed characters (for $(...)) */
    int prompt;                 /* 1: next tty line gets PS1, 2: PS2 */
    int have_tok;
    int tok;
    char *tokval;
    int tokquoted;
    int tokfd;
    int tokrtype;
    int toklineno;
    struct redir *heredocs;     /* pending here-documents */
    struct redir **heredocs_tail;
    int alias_blank;            /* last alias ended in a blank: check next word too */
    jmp_buf *err;
    int nested;                 /* inside $(...) */
};

struct source *source_string(const char *s, size_t len);
struct source *source_fd(int fd, int unbuffered);
struct source *source_tty(void);
void source_free(struct source *s);
void parser_init(struct parser *p, struct source *src);
void parser_done(struct parser *p);

#define PARSE_EOF   ((struct node *) 1)
#define PARSE_ERROR ((struct node *) 2)
/* Next complete command (up to a newline): a tree, NULL (empty line),
   PARSE_EOF or PARSE_ERROR (message printed) */
struct node *parse_command(struct parser *p);
/* Parses "list )" from a string starting just after "$(", returns the
   tree and stores the length consumed (including the ')') */
struct node *parse_cmdsubst(struct arena *a, const char *s, size_t len, size_t *used);
int pgetc(struct parser *p);
void pungetc(struct parser *p, int c);
int is_name(const char *s);
int is_name_char(int c);
int is_name_start(int c);
int is_keyword(const char *s);
int source_at_eof(struct parser *p);

/* ------------------------------------------------------------------ expansion */

/* Field expansion of a word list: words -> fields (with splitting and globbing) */
void expand_fields(char **words, int n, struct strv *out);
/* Expansion without field splitting / globbing (assignments, redirections, case word) */
char *expand_str(const char *word);
/* Like expand_str with tilde expansion after ':' too */
char *expand_assign(const char *word);
/* Pattern for fnmatch: quoted characters escaped */
char *expand_pattern(const char *word);
/* Here-doc body */
char *expand_heredoc(const char *body);
/* PS1/PS2/PS4 after backslash escapes */
char *expand_prompt_str(const char *s);
/* Removes quotes without expanding (here-doc delimiters) */
char *unquote(const char *word, int *quoted);
/* Runs a command substitution body, returns its output without trailing newlines */
char *cmdsubst_output(struct node *n);
extern int cmdsubst_status;    /* status of the last command substitution, -1 if none */

/* Arithmetic */
int arith_eval(const char *expr, intmax_t *result);   /* 0 ok, -1 error (printed) */

/* Glob-like matching for case and ${x#pat} */
int pmatch(const char *pattern, const char *s);

/* ------------------------------------------------------------------ variables */

#define V_EXPORT    0x01
#define V_READONLY  0x02

const char *getvar(const char *name);
int setvar(const char *name, const char *value, int flags);  /* -1 if read-only */
int setvar_int(const char *name, intmax_t v);
int unsetvar(const char *name);                            /* -1 if read-only */
int var_flags(const char *name);                           /* -1 if not existing */
void var_setflags(const char *name, int flags);
int assign_word(const char *assign, int flags);            /* "name=value" raw -> expanded */
char **build_env(void);
void vars_init(char **envp);
void vars_list(int mode);   /* 0: set, 1: export -p, 2: readonly -p */

/* Function-local variables and temporary assignments */
void scope_push(void);
void scope_pop(void);
void scope_local(const char *name);   /* saves the variable in the innermost scope */
int scope_depth(void);
void scope_unwind(int depth);

/* Positional parameters */
struct params {
    int argc;           /* $# */
    char **argv;        /* $1..: malloc'd, NULL terminated */
};
extern struct params posparams;
extern char *arg0;
void params_set(char **argv, int argc);           /* copies */
void params_free(struct params *p);

/* Functions */
struct func {
    char *name;
    struct node *body;
    struct arena *arena;
    int refs;
    struct func *next;
};
struct func *func_lookup(const char *name);
void func_define(const char *name, struct node *body);
int func_unset(const char *name);
void func_release(struct func *f);
void funcs_list(void);

/* Aliases */
struct alias {
    char *name;
    char *value;
    int busy;
    struct alias *next;
};
struct alias *alias_lookup(const char *name);
void alias_set(const char *name, const char *value);
int alias_unset(const char *name);
void alias_unset_all(void);
void alias_print(struct alias *a);
void alias_list(void);

/* ------------------------------------------------------------------ shell state */

struct shopts {
    int allexport;      /* -a */
    int errexit;        /* -e */
    int noglob;         /* -f */
    int noclobber;      /* -C */
    int nounset;        /* -u */
    int verbose;        /* -v */
    int xtrace;         /* -x */
    int monitor;        /* -m */
    int notify;         /* -b */
    int noexec;         /* -n */
    int ignoreeof;
    int pipefail;
    int interactive;    /* -i */
    int login;          /* -l */
    int stdin_cmds;     /* -s */
    int hashall;        /* -h (no-op) */
    int emacs, vi;      /* accepted, emacs-like editing always */
};
extern struct shopts opt;

extern int laststatus;          /* $? */
extern pid_t rootpid;           /* $$ */
extern pid_t lastbgpid;         /* $! (0 = none) */
extern int in_subshell;         /* >0 in a forked subshell */
extern int funcnest;            /* function call depth */
extern int loopnest;            /* loop depth */
extern int evalskip;            /* pending break/continue/return */
extern int skipcount;
#define SKIP_BREAK      1
#define SKIP_CONTINUE   2
#define SKIP_RETURN     3
extern const char *script_name; /* for error messages, NULL when interactive */
extern int cur_lineno;
extern int exitstatus_pending;

/* Aborts the current command: back to the prompt (interactive) or exit */
void sh_abort(int status) __attribute__((noreturn));
void sh_exit(int status) __attribute__((noreturn));
extern jmp_buf *toplevel;

char *opt_flags_string(void);   /* $- */
int set_option_letter(int c, int on);
int set_option_name(const char *name, int on);
void print_options(int reusable);

/* ------------------------------------------------------------------ execution */

#define EV_EXIT     0x01    /* last command of a (sub)shell: may exec without forking */
#define EV_TESTED   0x02    /* exit status tested: no errexit */
#define EV_BG       0x04

int exec_node(struct node *n, int flags);
/* In a forked child: no job control, traps reset, signals default (bg: SIGINT/SIGQUIT ignored) */
void subshell_enter(int bg);
int eval_string(const char *s, int flags);
int eval_source(struct source *src, int flags);   /* parses and runs to EOF */
int source_file(const char *path, int must_exist);

/* Redirections */
int redir_mark(void);
int redir_apply(struct redir *r, int save);   /* 0 ok, -1 error (printed) */
void redir_restore(int mark);
void redir_forget(int mark);                  /* exec: keep the redirections */
int fd_move_high(int fd);                     /* dup to >= 10 with FD_CLOEXEC */
void fd_register(int *p);                     /* internal fd, moved away from redirections */
void fd_unregister(int *p);
void exec_unwind(void);

/* Command search */
#define CMD_NOTFOUND    0
#define CMD_BUILTIN     1
#define CMD_SPECIAL     2
#define CMD_FUNCTION    3
#define CMD_EXTERNAL    4
#define CMD_KEYWORD     5
#define CMD_ALIAS       6
char *find_in_path(const char *name, const char *path, int *err);
void shell_exec(char **argv, char **envp) __attribute__((noreturn));
int command_type(const char *name, char **path_out, int skip_funcs);

/* Builtins */
typedef int (*builtin_fn)(int argc, char **argv);
struct builtin {
    const char *name;
    builtin_fn fn;
    int special;
};
const struct builtin *builtin_lookup(const char *name);
extern const struct builtin builtins[];
int run_builtin(const struct builtin *b, int argc, char **argv);
int bltin_test(int argc, char **argv);
int bltin_printf(int argc, char **argv);
int bltin_echo(int argc, char **argv);

/* ------------------------------------------------------------------ jobs */

#define PS_RUNNING  0
#define PS_STOPPED  1
#define PS_DONE     2

struct proc {
    pid_t pid;
    int status;     /* raw wait status */
    int state;
};

struct job {
    int id;             /* 0 = free slot */
    pid_t pgid;
    struct proc *procs;
    int nprocs;
    int state;
    int bg;
    int notified;
    int changed;        /* state changed since last report */
    char *cmd;
    int seq;            /* for current/previous job */
};

extern int jobctl;      /* job control active */
extern int ttyfd;
struct job *job_new(void);
void job_set_cmd(struct job *j, struct node *n);
pid_t job_fork(struct job *j, int fg);
int job_wait(struct job *j);          /* foreground wait: exit status */
void job_free(struct job *j);
void jobs_reap(int block);            /* updates states (WNOHANG unless block) */
void jobs_notify(void);               /* "Done" notices (interactive) */
struct job *job_find(const char *spec, int quiet);
struct job *job_by_pid(pid_t pid);
int job_status(struct job *j);        /* exit status of the last process */
int jobs_count(void);
void jobs_init(void);
void jobs_list(int mode, int argc, char **argv);
int job_fg(struct job *j);
int job_bg(struct job *j);
int wait_status(int raw);             /* raw wait status -> shell status */
int wait_for_pid(pid_t pid, int interruptible); /* `wait pid` semantics */
int jobs_any_stopped(void);
void jobs_forget_all(void);

/* ------------------------------------------------------------------ traps / signals */

#define NSIGS 32
void traps_init(void);
int trap_set(int sig, const char *action);    /* NULL = default, "" = ignore */
void traps_run_pending(void);
void traps_reset_subshell(void);
void traps_list(void);
const char *trap_action(int sig);
int sig_number(const char *name);             /* "INT", "SIGINT", "2", "EXIT" -> number, -1 */
const char *sig_name(int sig);
void signals_interactive(int on);
void signals_child_default(int bg);
extern volatile int pending_signals;
extern volatile int sigint_pending;
void check_interrupt(void);                   /* SIGINT in interactive shell -> abort */
void run_exit_trap(void);

/* ------------------------------------------------------------------ line editor */

/* Returns a malloc'd line including '\n', "" for Ctrl+C, NULL at EOF */
char *lineedit_read(const char *prompt);
extern int lineedit_interrupted;
void history_add(const char *line);
void history_load(void);
void history_save(void);
void history_list(void);
char *prompt_expand(const char *ps);   /* PS1 escapes + parameter expansion */
int prompt_visible_len(const char *p);
void term_save(void);
void term_restore(void);

#endif
