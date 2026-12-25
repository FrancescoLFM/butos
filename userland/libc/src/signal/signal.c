/* Signal handling: sigaction with the libc trampoline, masks, helpers */

#include <signal.h>
#include <setjmp.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include "../internal/syscall.h"

void __restore(void);

int sigaction(int sig, const struct sigaction *act, struct sigaction *old)
{
    struct butos_sigaction kact, kold;
    long r;

    if (act && (act->sa_flags & SA_SIGINFO)) {
        errno = EINVAL;
        return -1;
    }
    if (act) {
        kact.sa_handler = act->sa_handler;
        kact.sa_mask = act->sa_mask;
        kact.sa_flags = (unsigned long) act->sa_flags | SA_RESTORER;
        kact.sa_restorer = __restore;
    }
    r = __sc3(SYS_sigaction, sig, act ? &kact : NULL, old ? &kold : NULL);
    if (r < 0)
        return -1;
    if (old) {
        memset(old, 0, sizeof *old);
        old->sa_handler = kold.sa_handler;
        old->sa_mask = kold.sa_mask;
        old->sa_flags = (int) (kold.sa_flags & ~(unsigned long) SA_RESTORER);
    }
    return 0;
}

sighandler_t signal(int sig, sighandler_t h)
{
    struct sigaction sa, old;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = h;
    sa.sa_flags = SA_RESTART;
    if (sigaction(sig, &sa, &old) < 0)
        return SIG_ERR;
    return old.sa_handler;
}

sighandler_t bsd_signal(int sig, sighandler_t h)
{
    return signal(sig, h);
}

sighandler_t sysv_signal(int sig, sighandler_t h)
{
    struct sigaction sa, old;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = h;
    sa.sa_flags = SA_RESETHAND | SA_NODEFER;
    if (sigaction(sig, &sa, &old) < 0)
        return SIG_ERR;
    return old.sa_handler;
}

int siginterrupt(int sig, int flag)
{
    struct sigaction sa;

    if (sigaction(sig, NULL, &sa) < 0)
        return -1;
    if (flag)
        sa.sa_flags &= ~SA_RESTART;
    else
        sa.sa_flags |= SA_RESTART;
    return sigaction(sig, &sa, NULL);
}

int sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
    return __sc3(SYS_sigprocmask, how, set, old);
}

int sigsuspend(const sigset_t *mask)
{
    return __sc1(SYS_sigsuspend, mask);
}

int sigpending(sigset_t *set)
{
    return __sc1(SYS_sigpending, set);
}

int sigwait(const sigset_t *set, int *sig)
{
    sigset_t pending, old, wait;
    int s;

    sigprocmask(SIG_BLOCK, set, &old);
    for (;;) {
        sigpending(&pending);
        for (s = 1; s < NSIG; s++) {
            if (sigismember(set, s) && sigismember(&pending, s)) {
                struct sigaction sa, osa;
                /* consume the pending signal by letting it run with an ignoring handler */
                memset(&sa, 0, sizeof sa);
                sa.sa_handler = SIG_IGN;
                sigaction(s, &sa, &osa);
                sigaction(s, &osa, NULL);
                sigprocmask(SIG_SETMASK, &old, NULL);
                *sig = s;
                return 0;
            }
        }
        wait = old;
        for (s = 1; s < NSIG; s++)
            if (sigismember(set, s))
                sigdelset(&wait, s);
        sigsuspend(&wait);
    }
}

int sigemptyset(sigset_t *set)
{
    *set = 0;
    return 0;
}

int sigfillset(sigset_t *set)
{
    *set = ~(sigset_t) 0;   /* signal n is bit n - 1 (BUTOS_SIGMASK) */
    return 0;
}

static int bad_signal(int sig)
{
    if (sig <= 0 || sig >= NSIG) {
        errno = EINVAL;
        return 1;
    }
    return 0;
}

int sigaddset(sigset_t *set, int sig)
{
    if (bad_signal(sig))
        return -1;
    *set |= (sigset_t) BUTOS_SIGMASK(sig);
    return 0;
}

int sigdelset(sigset_t *set, int sig)
{
    if (bad_signal(sig))
        return -1;
    *set &= ~(sigset_t) BUTOS_SIGMASK(sig);
    return 0;
}

int sigismember(const sigset_t *set, int sig)
{
    if (bad_signal(sig))
        return -1;
    return (*set & (sigset_t) BUTOS_SIGMASK(sig)) != 0;
}

int sigisemptyset(const sigset_t *set)
{
    return *set == 0;
}

int sigaltstack(const stack_t *ss, stack_t *old)
{
    (void) ss;
    if (old) {
        old->ss_sp = NULL;
        old->ss_size = 0;
        old->ss_flags = SS_DISABLE;
    }
    errno = ENOSYS;
    return ss ? -1 : 0;
}

static int mask_one(int how, int sig)
{
    sigset_t s = 0;
    if (sigaddset(&s, sig) < 0)
        return -1;
    return sigprocmask(how, &s, NULL);
}

int sighold(int sig)
{
    return mask_one(SIG_BLOCK, sig);
}

int sigrelse(int sig)
{
    return mask_one(SIG_UNBLOCK, sig);
}

int sigignore(int sig)
{
    return signal(sig, SIG_IGN) == SIG_ERR ? -1 : 0;
}

int sigpause(int sig)
{
    sigset_t s;

    sigprocmask(SIG_BLOCK, NULL, &s);
    sigdelset(&s, sig);
    return sigsuspend(&s);
}

int raise(int sig)
{
    return kill(getpid(), sig);
}

int sigqueue(pid_t pid, int sig, const union sigval val)
{
    (void) val;
    return kill(pid, sig);
}

void siglongjmp(sigjmp_buf env, int val)
{
    if (env->__saved)
        sigprocmask(SIG_SETMASK, &env->__mask, NULL);
    longjmp(env, val);
}

void psignal(int sig, const char *msg)
{
    if (msg && *msg)
        fprintf(stderr, "%s: %s\n", msg, strsignal(sig));
    else
        fprintf(stderr, "%s\n", strsignal(sig));
}

void psiginfo(const siginfo_t *si, const char *msg)
{
    psignal(si->si_signo, msg);
}
