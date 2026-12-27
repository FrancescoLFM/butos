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
#define SA_SIGINFO      0x00000004  /* the handler also gets a siginfo_t and the context */
#define SA_RESTORER     0x04000000
#define SA_ONSTACK      0x08000000
#define SA_RESTART      0x10000000
#define SA_NODEFER      0x40000000
#define SA_RESETHAND    0x80000000

/* si_code: who sent the signal */
#define SI_USER         0       /* kill */
#define SI_KERNEL       0x80
#define SI_TKILL        -6      /* pthread_kill, raise */
#define CLD_EXITED      1       /* SIGCHLD */
#define CLD_KILLED      2
#define CLD_DUMPED      3
#define CLD_TRAPPED     4
#define CLD_STOPPED     5
#define CLD_CONTINUED   6
#define SEGV_MAPERR     1       /* SIGSEGV: nothing at the address */
#define SEGV_ACCERR     2       /* or not accessible that way */
#define BUS_ADRERR      2       /* SIGBUS: past the end of a mapped file */

union sigval {
    int             sival_int;
    void           *sival_ptr;
};

/*
 * What a SA_SIGINFO handler knows about its signal. Signals are not queued:
 * of several equal pending ones only the first is remembered.
 */
typedef struct butos_siginfo {
    int             si_signo;
    int             si_errno;
    int             si_code;
    __b_pid_t       si_pid;     /* sender, or child */
    __b_uid_t       si_uid;
    int             si_status;  /* SIGCHLD: exit status or signal */
    void           *si_addr;    /* faults: address (SIGSEGV) or instruction */
    union sigval    si_value;
} siginfo_t;

/* Third argument of a SA_SIGINFO handler: the interrupted context, which can be changed */
struct butos_sigcontext {
    __b_sigset_t    oldmask;
    unsigned long   eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
};

/*
 * Argument of SYS_sigaction. The kernel delivers a signal by pushing a
 * frame on the user stack and jumping to sa_handler(sig), or to
 * sa_handler(sig, siginfo_t *, struct butos_sigcontext *) with SA_SIGINFO,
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
