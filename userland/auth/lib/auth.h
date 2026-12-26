#ifndef AUTH_H
#define AUTH_H

#include <pwd.h>
#include <stdio.h>
#include <sys/types.h>

/*
 * What login, su, sudo, passwd and the account tools share.
 *
 * Several of these programs are set-user-ID root: whoever runs them chooses
 * arguments, environment, descriptors, working directory and signals.
 */

#define PATH_LOGIN      "/bin:/usr/bin:/sbin:/usr/sbin"
#define PASSWORD_MAX    256
#define NAME_LEN_MAX    32

/* ---- passwords (password.c) ---- */

enum { AUTH_SET, AUTH_NONE, AUTH_LOCKED };

/* Whether the account has a password, needs none, or can't log in with one */
int auth_state(const struct passwd *pw);
/* Whether password is the one of pw. With pw NULL (no such user) it says no in the same time */
int auth_check(const struct passwd *pw, const char *password);
/* Hash of a new password with a random salt */
const char *auth_hash(const char *password);
/*
 * Reads a password from the terminal without echo, giving up after timeout
 * seconds (0: never). With use_stdin (or without a terminal, if allowed by
 * passing 2) it is a line of the standard input. NULL if interrupted with ^C,
 * at end of file and at the timeout. The result is overwritten by the next call.
 */
const char *auth_read_password(const char *prompt, int use_stdin, unsigned timeout);
/* Asks twice for a new password for name and checks it; NULL after three failures.
   Root's choices are only commented on */
const char *auth_new_password(const char *name, const char *old, int by_root);

/* ---- identity (session.c) ---- */

/* Takes the groups and ids of pw for good, or exits */
void auth_become(const struct passwd *pw);
/* A copy that survives further getpw* calls */
struct passwd *auth_copy_pw(const struct passwd *pw);
/* The user who runs the program (real uid), or exits */
struct passwd *auth_whoami(void);
/* environ becomes just TERM, language, PATH and who pw is */
void auth_new_env(const struct passwd *pw);
/* Runs the shell; login: as a login shell. Doesn't return */
void auth_exec_shell(const char *shell, int login, char *const args[]) __attribute__((noreturn));
/* Appends a line to /var/log/auth.log */
void auth_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* The terminal as /dev/console, /dev/pts/0..., "?" if none */
const char *auth_tty(void);
/* Signals of the keyboard and of a hangup don't interrupt what follows */
void auth_block_signals(void);

/* ---- databases (db.c) ---- */

/* A file of lines, name first and fields separated by colons. All changes happen
   with lckpwdf() held and become visible at db_save, which replaces the file */
struct db {
    const char *path;
    mode_t mode;
    char **lines;               /* NULL: deleted */
    int count, changed;
};

extern struct db db_passwd, db_group, db_shadow;

/* Locks and reads all three, or exits. From here on the real user is root too */
void db_open(void);
/* Writes what has changed and unlocks, or exits */
void db_close(void);
/* Line index of the entry, -1 if there is none */
int db_find(struct db *db, const char *name);
/* Field n (from 0) as a new string, "" if missing */
char *db_get(struct db *db, int line, int n);
void db_set(struct db *db, int line, int n, const char *value);
void db_add(struct db *db, const char *line);
void db_delete(struct db *db, int line);
/* Adds or removes user in the members of a line of db_group; whether it changed */
int db_member(int line, const char *user, int add);
/* Sets the hash in /etc/shadow, adding the entry if needed */
void db_set_password(const char *name, const char *hash);

/* Whether s can be the name of a user or of a group */
int auth_valid_name(const char *s);
/* Whether s can be a field: no colons, no newlines, not too long */
int auth_valid_field(const char *s);

/* ---- /etc/sudoers (sudoers.c) ---- */

#define PATH_SUDOERS    "/etc/sudoers"

struct sudo_rule {
    char *who;                  /* user, %group, #uid or ALL */
    char *runas;                /* users separated by commas; NULL: only root */
    char *command;              /* path (or ALL) and arguments */
    int negated, nopasswd;
    struct sudo_rule *next;
};

struct sudoers {
    struct sudo_rule *rules;    /* in order: the last one that matches wins */
    int timeout;                /* minutes a password lasts, 0: always ask, < 0: until the logout */
    int tries;
    char *path;
    char *env_keep;             /* names separated by spaces */
};

/* Number of errors, each described on err; f stays open */
int sudoers_parse(struct sudoers *s, FILE *f, const char *name, FILE *err);
/* Opens the file making sure that only root can have written it; NULL: described on stderr */
FILE *sudoers_open(const char *path);

#endif
