#ifndef _BUTOS_SIGNAL_H
#define _BUTOS_SIGNAL_H

#include <butos/types.h>

/* Same numbers as Linux i386 */
#define SIGHUP       1
#define SIGINT       2
#define SIGQUIT      3
#define SIGILL       4
#define SIGTRAP      5
#define SIGABRT      6
#define SIGIOT       SIGABRT
#define SIGBUS       7
#define SIGFPE       8
#define SIGKILL      9
#define SIGUSR1     10
#define SIGSEGV     11
#define SIGUSR2     12
#define SIGPIPE     13
#define SIGALRM     14
#define SIGTERM     15
#define SIGSTKFLT   16
#define SIGCHLD     17
#define SIGCONT     18
#define SIGSTOP     19
#define SIGTSTP     20
#define SIGTTIN     21
#define SIGTTOU     22
#define SIGURG      23
#define SIGXCPU     24
#define SIGXFSZ     25
#define SIGVTALRM   26
#define SIGPROF     27
#define SIGWINCH    28
#define SIGIO       29
#define SIGPWR      30
#define SIGSYS      31
#define BUTOS_NSIG  32      /* signals are 1..31 */

/* Bit of sig in a __b_sigset_t (as on Linux: signal n is bit n - 1) */
#define BUTOS_SIGMASK(sig)  (1UL << ((sig) - 1))

#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

#define BUTOS_SIG_DFL   ((void (*)(int)) 0)
#define BUTOS_SIG_IGN   ((void (*)(int)) 1)
#define BUTOS_SIG_ERR   ((void (*)(int)) -1)

#define SA_NOCLDSTOP    0x00000001
#define SA_SIGINFO      0x00000004  /* not supported: rejected with EINVAL */
#define SA_RESTORER     0x04000000
#define SA_ONSTACK      0x08000000
#define SA_RESTART      0x10000000
#define SA_NODEFER      0x40000000
#define SA_RESETHAND    0x80000000

/*
 * Argument of SYS_sigaction. The kernel delivers a signal by pushing a
 * struct butos_sigframe on the user stack and jumping to sa_handler(sig)
 * with sa_restorer as return address: the restorer must call SYS_sigreturn
 * (the libc always sets it, with SA_RESTORER).
 */
struct butos_sigaction {
    void          (*sa_handler)(int);
    __b_sigset_t    sa_mask;
    unsigned long   sa_flags;
    void          (*sa_restorer)(void);
};

#endif
