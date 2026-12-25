#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <butos/errno.h>
#include <butos/signal.h>

long sys_sigaction(int sig, const void *uact, void *uoldact)
{
    struct butos_sigaction act, *cur;

    if (sig <= 0 || sig >= BUTOS_NSIG)
        return -EINVAL;
    cur = &current->sigactions[sig];
    if (uact != NULL) {
        if (copy_from_user(&act, uact, sizeof(act)))
            return -EFAULT;
        if (sig == SIGKILL || sig == SIGSTOP || (act.sa_flags & SA_SIGINFO))
            return -EINVAL;
    }
    if (uoldact != NULL && copy_to_user(uoldact, cur, sizeof(*cur)))
        return -EFAULT;
    if (uact != NULL) {
        act.sa_mask &= ~SIG_UNBLOCKABLE;
        *cur = act;
        /* Ignoring a signal discards it if pending */
        if (act.sa_handler == BUTOS_SIG_IGN || (act.sa_handler == BUTOS_SIG_DFL &&
            (sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH)))
            current->pending &= ~SIGBIT(sig);
    }

    return 0;
}

long sys_sigprocmask(int how, const unsigned long *uset, unsigned long *uoldset)
{
    __b_sigset_t set, old = current->blocked;

    if (uset != NULL) {
        if (copy_from_user(&set, uset, sizeof(set)))
            return -EFAULT;
        switch (how) {
        case SIG_BLOCK:
            current->blocked |= set;
            break;
        case SIG_UNBLOCK:
            current->blocked &= ~set;
            break;
        case SIG_SETMASK:
            current->blocked = set;
            break;
        default:
            return -EINVAL;
        }
        current->blocked &= ~SIG_UNBLOCKABLE;
    }
    if (uoldset != NULL && copy_to_user(uoldset, &old, sizeof(old)))
        return -EFAULT;

    return 0;
}

long sys_sigreturn(void)
{
    return signal_sigreturn(current->tf);
}

long sys_sigsuspend(const unsigned long *umask)
{
    __b_sigset_t mask;

    if (copy_from_user(&mask, umask, sizeof(mask)))
        return -EFAULT;
    current->saved_mask = current->blocked;
    current->has_saved_mask = 1;
    current->blocked = mask & ~SIG_UNBLOCKABLE;
    while (sleep_on(NULL, 0) != -EINTR)
        ;

    return -EINTR;
}

long sys_sigpending(unsigned long *uset)
{
    __b_sigset_t set = current->pending & current->blocked;

    return copy_to_user(uset, &set, sizeof(set));
}

long sys_pause(void)
{
    while (sleep_on(NULL, 0) != -EINTR)
        ;

    return -EINTR;
}

long sys_alarm(unsigned int seconds)
{
    uint32_t left = 0;

    if (current->alarm_tick)
        left = (current->alarm_tick - ticks + BUTOS_HZ - 1) / BUTOS_HZ;
    if (current->alarm_tick && left == 0)
        left = 1;
    current->alarm_tick = seconds ? ticks + seconds * BUTOS_HZ : 0;
    if (seconds && current->alarm_tick == 0)
        current->alarm_tick = 1;

    return (long) left;
}
