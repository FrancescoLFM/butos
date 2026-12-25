#ifndef _SIGNAL_H
#define _SIGNAL_H

#include <features.h>
#include <sys/types.h>
#include <butos/signal.h>

__BEGIN_DECLS

typedef int sig_atomic_t;
typedef void (*sighandler_t)(int);
typedef sighandler_t sig_t;

#define NSIG        BUTOS_NSIG
#define _NSIG       BUTOS_NSIG
#define SIGRTMIN    32
#define SIGRTMAX    31
#define SIG_DFL     BUTOS_SIG_DFL
#define SIG_IGN     BUTOS_SIG_IGN
#define SIG_ERR     BUTOS_SIG_ERR
#define SIG_HOLD    ((void (*)(int)) 2)

union sigval {
    int     sival_int;
    void   *sival_ptr;
};

/* Only filled by the libc itself (raise/sigqueue emulation); SA_SIGINFO is not supported */
typedef struct {
    int     si_signo;
    int     si_errno;
    int     si_code;
    pid_t   si_pid;
    uid_t   si_uid;
    int     si_status;
    void   *si_addr;
    union sigval si_value;
} siginfo_t;

struct sigaction {
    void          (*sa_handler)(int);
    sigset_t        sa_mask;
    int             sa_flags;
    void          (*sa_restorer)(void);
    void          (*sa_sigaction)(int, siginfo_t *, void *);
};

typedef struct {
    void   *ss_sp;
    int     ss_flags;
    size_t  ss_size;
} stack_t;

#define SS_ONSTACK  1
#define SS_DISABLE  2
#define MINSIGSTKSZ 2048
#define SIGSTKSZ    8192

#define SI_USER     0

int     kill(pid_t, int);
int     killpg(pid_t, int);
int     raise(int);
sighandler_t signal(int, sighandler_t);
sighandler_t bsd_signal(int, sighandler_t);
sighandler_t sysv_signal(int, sighandler_t);
int     sigaction(int, const struct sigaction *__b_restrict, struct sigaction *__b_restrict);
int     sigprocmask(int, const sigset_t *__b_restrict, sigset_t *__b_restrict);
int     sigsuspend(const sigset_t *);
int     sigpending(sigset_t *);
int     sigwait(const sigset_t *__b_restrict, int *__b_restrict);
int     sigemptyset(sigset_t *);
int     sigfillset(sigset_t *);
int     sigaddset(sigset_t *, int);
int     sigdelset(sigset_t *, int);
int     sigismember(const sigset_t *, int);
int     sigisemptyset(const sigset_t *);
int     siginterrupt(int, int);
int     sigaltstack(const stack_t *__b_restrict, stack_t *__b_restrict);
int     sighold(int);
int     sigrelse(int);
int     sigignore(int);
int     sigpause(int);
void    psignal(int, const char *);
void    psiginfo(const siginfo_t *, const char *);
int     sigqueue(pid_t, int, const union sigval);

extern const char *const sys_siglist[];

__END_DECLS

#endif
