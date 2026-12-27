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

struct sigaction {
    __extension__ union {
        void      (*sa_handler)(int);
        void      (*sa_sigaction)(int, siginfo_t *, void *);
    };
    sigset_t        sa_mask;
    int             sa_flags;
    void          (*sa_restorer)(void);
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
int     sigwaitinfo(const sigset_t *__b_restrict, siginfo_t *__b_restrict);
struct timespec;
int     sigtimedwait(const sigset_t *__b_restrict, siginfo_t *__b_restrict, const struct timespec *__b_restrict);
int     pthread_kill(unsigned long, int);
int     pthread_sigmask(int, const sigset_t *__b_restrict, sigset_t *__b_restrict);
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
