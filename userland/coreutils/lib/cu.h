/*
 * libcu: helpers shared by the butos coreutils (userland/coreutils/<prog>/).
 * Built as libcu.a and linked by every utility through ../cu.mk.
 *
 * Error convention: functions print their own diagnostics in the usual
 * "prog: path: strerror" form (err.h, __progname) and return -1 on failure.
 */
#ifndef CU_H
#define CU_H

#include <sys/types.h>
#include <sys/stat.h>
#include <stddef.h>
#include <time.h>
#include <stdio.h>

/* ---- I/O (io.c) ---- */

/* Writes all of buf, retrying on short writes and EINTR: 0 or -1 (errno) */
int cu_write_all(int fd, const void *buf, size_t len);
/* Copies in to out until EOF: 0, -1 on a read error, -2 on a write error */
int cu_copy_fd(int in, int out);
/* Opens an input operand: "-" is standard input (returns 0) */
int cu_open_in(const char *path);
/* Closes what cu_open_in returned (does not close standard input) */
void cu_close_in(int fd);
/* Asks a yes/no question on stderr and reads the answer from stdin:
   1 when the answer starts with 'y' or 'Y' */
int cu_confirm(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* Flushes stdout; on a write error prints it and returns 1, else status */
int cu_finish(int status);
/* Prints "usage: <text>" on stderr and exits with status */
void cu_usage(int status, const char *text) __attribute__((noreturn));

/* Opens an input operand as a stdio stream ("-" is stdin): NULL + warn */
FILE *cu_fopen_in(const char *path);
void cu_fclose_in(FILE *f);
/* Whole contents of an input operand (malloc'd, *len bytes, NUL added) */
char *cu_slurp(const char *path, size_t *len);

/* ---- Paths (path.c) ---- */

/* dir + "/" + name without doubling the slash; malloc'd (exits on ENOMEM) */
char *cu_join(const char *dir, const char *name);
/* Last component of path, ignoring trailing slashes; malloc'd */
char *cu_base(const char *path);
/* Directory part of path ("." when there is none); malloc'd */
char *cu_parent(const char *path);
/* Canonical absolute path (symbolic links resolved, . and .. removed).
   mode: 'e' every component must exist, 'f' all but the last (readlink -f,
   realpath default), 'm' none. NULL with errno on failure; malloc'd. */
char *cu_canonical(const char *path, int mode);
/* Same file? (dev/ino, confirmed by realpath when inodes are not reliable) */
int cu_same_file(const char *a, const struct stat *sa, const char *b, const struct stat *sb);
/* Is path inside (or equal to) dir? Both must exist */
int cu_is_inside(const char *path, const char *dir);
/* Exits on allocation failure */
void *cu_xmalloc(size_t n);
char *cu_xstrdup(const char *s);

/* ---- Modes (mode.c) ---- */

/* "drwxr-xr-x" (10 chars + NUL) */
void cu_mode_string(mode_t mode, char buf[11]);
/* Applies an octal or symbolic (u+x,go-w,a=rX,...) mode to old: 0, -1 when
   spec is invalid. Without who letters the umask masks the change. */
int cu_parse_mode(const char *spec, mode_t old, int is_dir, mode_t *out);

/* ---- Numbers and sizes (num.c) ---- */

/* Human readable size, 1024 based (1.5K, 23M): buf of at least 16 bytes */
char *cu_human(long long n, char *buf);
/* Parses a non negative decimal count with an optional suffix
   (b=512, K/k=1024, M, G; KB=1000...): 0 or -1 */
int cu_parse_size(const char *s, long long *out);
/* Strict decimal integer: 0 or -1 */
int cu_parse_long(const char *s, long *out);

/* Signal number from a name (TERM, SIGTERM, term) or a number: -1 if unknown */
int cu_parse_signal(const char *s);
/* Duration in seconds with an optional s/m/h/d suffix ("1.5", "2m"): 0 or -1 */
int cu_parse_duration(const char *s, double *out);

/* ---- Users and groups (ids.c) ---- */

const char *cu_user_name(uid_t uid);    /* name, or the number as text */
const char *cu_group_name(gid_t gid);
int cu_parse_uid(const char *s, uid_t *out); /* name or number: 0 or -1 */
int cu_parse_gid(const char *s, gid_t *out);

/* ---- Dates (date.c) ---- */

/* "@epoch", "now", "today", "yesterday", "tomorrow", "YYYY-MM-DD",
   "YYYY-MM-DD HH:MM[:SS]", "YYYY-MM-DDTHH:MM[:SS]", "HH:MM[:SS]",
   optionally followed by " UTC" or "Z" (all times are UTC on butos) */
int cu_parse_date(const char *s, time_t *out);
/* touch -t / date MMDDhhmm form: [[CC]YY]MMDDhhmm[.SS] */
int cu_parse_stamp(const char *s, time_t *out);
/* POSIX date operand: MMDDhhmm[[CC]YY] */
int cu_parse_date_operand(const char *s, time_t *out);

/* ---- Tree operations (tree.c) ---- */

struct cu_rm_opts {
    int force;      /* -f: no prompts, ignore missing files */
    int interactive;/* -i */
    int recursive;  /* -r/-R */
    int dir;        /* -d: remove empty directories */
    int verbose;    /* -v */
};
/* rm semantics on one operand: 0 or -1 (diagnostic printed) */
int cu_remove(const char *path, const struct cu_rm_opts *o);

struct cu_cp_opts {
    int recursive;  /* -R/-r */
    int force;      /* -f: unlink a destination that can't be opened */
    int interactive;/* -i */
    int no_clobber; /* -n */
    int preserve;   /* -p: mode, times, owner */
    int verbose;    /* -v */
    int deref;      /* symbolic links followed: CU_DEREF_* */
};
enum { CU_DEREF_NONE, CU_DEREF_ARGS, CU_DEREF_ALL };
/* Copies src to dst (dst is the final name): 0 or -1 */
int cu_copy(const char *src, const char *dst, const struct cu_cp_opts *o);

/* ---- Tab stops (tabs.c) ---- */

#define CU_TABS_MAX 64
struct cu_tabs {
    int n;
    long stops[CU_TABS_MAX];    /* one entry: every n columns */
};
int cu_parse_tabs(const char *s, struct cu_tabs *t);
/* Column of the next tab stop after col (0 based) */
long cu_next_tab(const struct cu_tabs *t, long col);

/* ---- Hashes (hash.c, sum.c) ---- */

enum { CU_MD5, CU_SHA256 };
struct cu_hash {
    int algo;
    unsigned int s[8];
    unsigned char buf[64];
    size_t used;
    unsigned long long len;
};
void cu_hash_init(struct cu_hash *h, int algo);
void cu_hash_update(struct cu_hash *h, const void *data, size_t len);
void cu_hash_final(struct cu_hash *h, char *out);
/* main() of md5sum/sha256sum: [-c] [--quiet|--status] [file...] */
int cu_sum_main(int argc, char *argv[], int algo);

#endif
