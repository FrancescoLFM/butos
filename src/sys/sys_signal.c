#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <arch/cpu.h>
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
        if (sig == SIGKILL || sig == SIGSTOP)
            return -EINVAL;
    }
    if (uoldact != NULL && copy_to_user(uoldact, cur, sizeof(*cur)))
        return -EFAULT;
    if (uact != NULL) {
        act.sa_mask &= ~SIG_UNBLOCKABLE;
        *cur = act;
        /* Ignoring a signal discards it if pending */
        if (act.sa_handler == BUTOS_SIG_IGN || (act.sa_handler == BUTOS_SIG_DFL &&
            (sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH))) {
            current->pending &= ~SIGBIT(sig);
            for (struct thread *t = current->threads; t != NULL; t = t->next)
                t->pending &= ~SIGBIT(sig);
        }
    }

    return 0;
}

long sys_sigprocmask(int how, const unsigned long *uset, unsigned long *uoldset)
{
    __b_sigset_t set, old = current_thread->blocked;

    if (uset != NULL) {
        if (copy_from_user(&set, uset, sizeof(set)))
            return -EFAULT;
        switch (how) {
        case SIG_BLOCK:
            current_thread->blocked |= set;
            break;
        case SIG_UNBLOCK:
            current_thread->blocked &= ~set;
            break;
        case SIG_SETMASK:
            current_thread->blocked = set;
            break;
        default:
            return -EINVAL;
        }
        current_thread->blocked &= ~SIG_UNBLOCKABLE;
    }
    if (uoldset != NULL && copy_to_user(uoldset, &old, sizeof(old)))
        return -EFAULT;

    return 0;
}

long sys_sigreturn(void)
{
    return signal_sigreturn(current_thread->tf);
}

long sys_sigsuspend(const unsigned long *umask)
{
    __b_sigset_t mask;

    if (copy_from_user(&mask, umask, sizeof(mask)))
        return -EFAULT;
    current_thread->saved_mask = current_thread->blocked;
    current_thread->has_saved_mask = 1;
    current_thread->blocked = mask & ~SIG_UNBLOCKABLE;
    while (sleep_on(NULL, 0) != -EINTR)
        ;

    return -EINTR;
}

long sys_sigpending(unsigned long *uset)
{
    __b_sigset_t set = (current->pending | current_thread->pending) & current_thread->blocked;

    return copy_to_user(uset, &set, sizeof(set));
}

long sys_pause(void)
{
    while (sleep_on(NULL, 0) != -EINTR)
        ;

    return -EINTR;
}

long sys_sigtimedwait(const unsigned long *uset, void *uinfo, const void *utimeout)
{
    struct thread *t = current_thread;
    uint32_t start = ticks, left = 0;
    struct timespec ts;
    __b_sigset_t set;
    siginfo_t info;
    int sig, err;

    if (copy_from_user(&set, uset, sizeof(set)))
        return -EFAULT;
    if (utimeout != NULL) {
        if (copy_from_user(&ts, utimeout, sizeof(ts)))
            return -EFAULT;
        err = timespec_to_ticks(&ts, &left);
        if (err)
            return err;
    }
    set &= ~SIG_UNBLOCKABLE;
    for (;;) {
        sig = signal_dequeue(set, &info);
        if (sig)
            break;
        if (utimeout != NULL && ticks - start >= left)
            return -EAGAIN;
        t->sigwait = set;
        err = sleep_on(NULL, utimeout != NULL ? left - (ticks - start) : 0);
        t->sigwait = 0;
        /* One of the set, or another one? */
        if (err == -EINTR && !((t->pending | current->pending) & set))
            return -EINTR;
    }
    if (uinfo != NULL && copy_to_user(uinfo, &info, sizeof(info)))
        return -EFAULT;

    return sig;
}

long sys_tkill(pid_t tid, int sig)
{
    siginfo_t info = { .si_code = SI_TKILL, .si_pid = current->pid, .si_uid = current->cred.uid };
    struct thread *t = thread_find(tid);

    if (sig < 0 || sig >= BUTOS_NSIG)
        return -EINVAL;
    if (t == NULL)
        return -ESRCH;
    if (sig)
        signal_send_thread(t, sig, &info);

    return 0;
}

#define ALARM_MAX_TICKS 0x7FFFFFFFu
#define USEC_PER_TICK   (1000000 / BUTOS_HZ)

/* SIGALRM in delay ticks (0: never) and then every interval ones (0: only once) */
static void set_alarm(uint32_t delay, uint32_t interval)
{
    uint32_t flags = irq_save();

    current->alarm_tick = delay ? ticks + delay : 0;
    if (delay && current->alarm_tick == 0)
        current->alarm_tick = 1;
    current->alarm_interval = delay ? interval : 0;
    irq_restore(flags);
}

long sys_alarm(unsigned int seconds)
{
    uint32_t left = 0;

    if (current->alarm_tick)
        left = (current->alarm_tick - ticks + BUTOS_HZ - 1) / BUTOS_HZ;
    if (current->alarm_tick && left == 0)
        left = 1;
    set_alarm(seconds * BUTOS_HZ, 0);

    return (long) left;
}

static long timeval_to_ticks(const struct timeval *tv, uint32_t *n)
{
    if (tv->tv_sec < 0 || tv->tv_usec < 0 || tv->tv_usec >= 1000000)
        return -EINVAL;
    if ((uint32_t) tv->tv_sec >= ALARM_MAX_TICKS / BUTOS_HZ)
        *n = ALARM_MAX_TICKS;
    else
        *n = (uint32_t) tv->tv_sec * BUTOS_HZ + ((uint32_t) tv->tv_usec + USEC_PER_TICK - 1) / USEC_PER_TICK;

    return 0;
}

static struct timeval ticks_to_timeval(uint32_t n)
{
    return (struct timeval) { (__b_time_t) (n / BUTOS_HZ), (long) (n % BUTOS_HZ * USEC_PER_TICK) };
}

long sys_getitimer(int which, void *uvalue)
{
    struct itimerval v;
    uint32_t flags, left = 0;

    if (which != ITIMER_REAL)
        return -EINVAL;
    flags = irq_save();
    if (current->alarm_tick)
        left = (int32_t) (current->alarm_tick - ticks) > 0 ? current->alarm_tick - ticks : 1;
    v.it_value = ticks_to_timeval(left);
    v.it_interval = ticks_to_timeval(current->alarm_interval);
    irq_restore(flags);

    return copy_to_user(uvalue, &v, sizeof(v)) ? -EFAULT : 0;
}

long sys_setitimer(int which, const void *unew, void *uold)
{
    struct itimerval v;
    uint32_t delay, interval;
    long err;

    if (which != ITIMER_REAL)
        return -EINVAL;
    if (copy_from_user(&v, unew, sizeof(v)))
        return -EFAULT;
    if (timeval_to_ticks(&v.it_value, &delay) || timeval_to_ticks(&v.it_interval, &interval))
        return -EINVAL;
    if (uold != NULL) {
        err = sys_getitimer(which, uold);
        if (err)
            return err;
    }
    set_alarm(delay, interval);

    return 0;
}
