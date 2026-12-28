#ifndef _UNISTD_H
#define _UNISTD_H

#include <features.h>
#include <sys/types.h>
#include <stdint.h>
#include <butos/fcntl.h>

__BEGIN_DECLS

#define STDIN_FILENO    0
#define STDOUT_FILENO   1
#define STDERR_FILENO   2

#define _POSIX_JOB_CONTROL      1
#define _POSIX_SAVED_IDS        1
#define _POSIX_NO_TRUNC         1
#define _POSIX_VDISABLE         0
#define _POSIX_CHOWN_RESTRICTED 1
#define _POSIX_REGEXP           1
#define _POSIX_SHELL            1
#define _POSIX_TIMERS           200809L
#define _POSIX_MONOTONIC_CLOCK  200809L
#define _POSIX_SPAWN            200809L
/* The *_r functions; there are no threads (see <pthread.h>) */
#define _POSIX_THREAD_SAFE_FUNCTIONS 200809L
#define _POSIX_MAPPED_FILES     200809L
#define _POSIX2_C_BIND          200809L
#define _POSIX2_C_DEV           200809L
#define _POSIX2_SW_DEV          200809L

extern char **environ;
extern char *optarg;
extern int optind, opterr, optopt, optreset;

ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
ssize_t pread(int, void *, size_t, off_t);
ssize_t pwrite(int, const void *, size_t, off_t);
int     close(int);
off_t   lseek(int, off_t, int);
int     pipe(int [2]);
int     pipe2(int [2], int);
int     dup(int);
int     dup2(int, int);
int     dup3(int, int, int);

pid_t   fork(void);
pid_t   vfork(void);
int     execve(const char *, char *const [], char *const []);
int     execv(const char *, char *const []);
int     execvp(const char *, char *const []);
int     execvpe(const char *, char *const [], char *const []);
int     execl(const char *, const char *, ...);
int     execlp(const char *, const char *, ...);
int     execle(const char *, const char *, ...);
int     fexecve(int, char *const [], char *const []);
__b_noreturn void _exit(int);

pid_t   getpid(void);
pid_t   getppid(void);
pid_t   gettid(void);
pid_t   getpgrp(void);
pid_t   getpgid(pid_t);
int     setpgid(pid_t, pid_t);
int     setpgrp(void);
pid_t   setsid(void);
pid_t   getsid(pid_t);
pid_t   tcgetpgrp(int);
int     tcsetpgrp(int, pid_t);

uid_t   getuid(void);
uid_t   geteuid(void);
gid_t   getgid(void);
gid_t   getegid(void);
int     setuid(uid_t);
int     setgid(gid_t);
int     seteuid(uid_t);
int     setegid(gid_t);
int     setreuid(uid_t, uid_t);
int     setregid(gid_t, gid_t);
int     setresuid(uid_t, uid_t, uid_t);
int     setresgid(gid_t, gid_t, gid_t);
int     getresuid(uid_t *, uid_t *, uid_t *);
int     getresgid(gid_t *, gid_t *, gid_t *);
int     getgroups(int, gid_t []);
int     setgroups(size_t, const gid_t *);
char   *getlogin(void);
int     getlogin_r(char *, size_t);

int     chdir(const char *);
int     fchdir(int);
char   *getcwd(char *, size_t);
char   *getwd(char *);
char   *get_current_dir_name(void);
int     access(const char *, int);
int     faccessat(int, const char *, int, int);
int     unlink(const char *);
int     unlinkat(int, const char *, int);
int     linkat(int, const char *, int, const char *, int);
int     symlinkat(const char *, int, const char *);
ssize_t readlinkat(int, const char *, char *, size_t);
int     fchownat(int, const char *, uid_t, gid_t, int);
int     rmdir(const char *);
int     link(const char *, const char *);
int     symlink(const char *, const char *);
ssize_t readlink(const char *__b_restrict, char *__b_restrict, size_t);
int     chown(const char *, uid_t, gid_t);
int     fchown(int, uid_t, gid_t);
int     lchown(const char *, uid_t, gid_t);
int     truncate(const char *, off_t);
int     ftruncate(int, off_t);
int     fsync(int);
int     fdatasync(int);
void    sync(void);

unsigned sleep(unsigned);
int     usleep(useconds_t);
unsigned alarm(unsigned);
unsigned ualarm(useconds_t, useconds_t);
int     pause(void);

int     isatty(int);
char   *ttyname(int);
int     ttyname_r(int, char *, size_t);
char   *ctermid(char *);

int     gethostname(char *, size_t);
int     getpeereid(int, uid_t *, gid_t *);
int     sethostname(const char *, size_t);
int     getdomainname(char *, size_t);
long    gethostid(void);
long    sysconf(int);
long    pathconf(const char *, int);
long    fpathconf(int, int);
size_t  confstr(int, char *, size_t);
int     getpagesize(void);
int     getdtablesize(void);
int     brk(void *);
void   *sbrk(intptr_t);
int     nice(int);
int     getopt(int, char *const [], const char *);
char   *getpass(const char *);
char   *crypt(const char *, const char *);
int     lockf(int, int, off_t);
void    swab(const void *__b_restrict, void *__b_restrict, ssize_t);
int     daemon(int, int);
int     acct(const char *);
int     chroot(const char *);
int     vhangup(void);

#define F_ULOCK 0
#define F_LOCK  1
#define F_TLOCK 2
#define F_TEST  3

/* sysconf names */
#define _SC_ARG_MAX             0
#define _SC_CHILD_MAX           1
#define _SC_CLK_TCK             2
#define _SC_NGROUPS_MAX         3
#define _SC_OPEN_MAX            4
#define _SC_STREAM_MAX          5
#define _SC_TZNAME_MAX          6
#define _SC_JOB_CONTROL         7
#define _SC_SAVED_IDS           8
#define _SC_VERSION             29
#define _SC_PAGESIZE            30
#define _SC_PAGE_SIZE           30
#define _SC_RE_DUP_MAX          44
#define _SC_LINE_MAX            43
#define _SC_2_VERSION           46
#define _SC_IOV_MAX             60
#define _SC_GETPW_R_SIZE_MAX    70
#define _SC_GETGR_R_SIZE_MAX    69
#define _SC_LOGIN_NAME_MAX      71
#define _SC_TTY_NAME_MAX        72
#define _SC_NPROCESSORS_CONF    83
#define _SC_NPROCESSORS_ONLN    84
#define _SC_PHYS_PAGES          85
#define _SC_AVPHYS_PAGES        86
#define _SC_SYMLOOP_MAX         173
#define _SC_HOST_NAME_MAX       180
#define _SC_MONOTONIC_CLOCK     149
#define _SC_TIMERS              11
#define _SC_BC_BASE_MAX         36
#define _SC_BC_DIM_MAX          37
#define _SC_BC_SCALE_MAX        38
#define _SC_BC_STRING_MAX       39
#define _SC_EXPR_NEST_MAX       42
#define _SC_COLL_WEIGHTS_MAX    40

/* pathconf names */
#define _PC_LINK_MAX            0
#define _PC_MAX_CANON           1
#define _PC_MAX_INPUT           2
#define _PC_NAME_MAX            3
#define _PC_PATH_MAX            4
#define _PC_PIPE_BUF            5
#define _PC_CHOWN_RESTRICTED    6
#define _PC_NO_TRUNC            7
#define _PC_VDISABLE            8
#define _PC_FILESIZEBITS        13
#define _PC_SYMLINK_MAX         19

/* confstr names */
#define _CS_PATH                0

__END_DECLS

#endif
