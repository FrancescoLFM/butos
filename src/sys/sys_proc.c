#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <proc/exec.h>
#include <proc/futex.h>
#include <arch/uaccess.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/thread.h>
#include <butos/time.h>
#include <butos/wait.h>

long sys_exit(int status)
{
    proc_exit(BUTOS_W_EXITCODE(status & 0xFF, 0));
}

long sys_fork(void)
{
    return proc_fork();
}

long sys_execve(const char *path, char *const *argv, char *const *envp)
{
    return exec_user(path, argv, envp);
}

static void ticks_to_timeval(uint32_t t, struct timeval *tv)
{
    tv->tv_sec = (__b_time_t) (t / BUTOS_HZ);
    tv->tv_usec = (__b_suseconds_t) (t % BUTOS_HZ) * (1000000 / BUTOS_HZ);
}

long sys_wait4(pid_t pid, int *ustatus, int options, void *urusage)
{
    uint32_t utime, stime;
    int status = 0;
    pid_t ret;

    if (options & ~(WNOHANG | WUNTRACED | WCONTINUED))
        return -EINVAL;
    ret = proc_wait(pid, &status, options, &utime, &stime);
    if (ret <= 0)
        return ret;
    if (ustatus != NULL && copy_to_user(ustatus, &status, sizeof(status)))
        return -EFAULT;
    if (urusage != NULL) {
        struct rusage ru;

        memset(&ru, 0, sizeof(ru));
        ticks_to_timeval(utime, &ru.ru_utime);
        ticks_to_timeval(stime, &ru.ru_stime);
        if (copy_to_user(urusage, &ru, sizeof(ru)))
            return -EFAULT;
    }

    return ret;
}

long sys_waitpid(pid_t pid, int *status, int options)
{
    return sys_wait4(pid, status, options, NULL);
}

long sys_getpid(void)
{
    return current->pid;
}

long sys_getppid(void)
{
    return current->parent != NULL ? current->parent->pid : 0;
}

long sys_kill(pid_t pid, int sig)
{
    return signal_kill(pid, sig);
}

long sys_setpgid(pid_t pid, pid_t pgid)
{
    return proc_setpgid(pid, pgid);
}

long sys_getpgid(pid_t pid)
{
    struct process *p = pid == 0 ? current : proc_find(pid);

    return p != NULL ? p->pgid : -ESRCH;
}

long sys_setsid(void)
{
    return proc_setsid();
}

long sys_getsid(pid_t pid)
{
    struct process *p = pid == 0 ? current : proc_find(pid);

    return p != NULL ? p->sid : -ESRCH;
}

long sys_getuid(void)
{
    return (long) current->cred.uid;
}

long sys_geteuid(void)
{
    return (long) current->cred.euid;
}

long sys_getgid(void)
{
    return (long) current->cred.gid;
}

long sys_getegid(void)
{
    return (long) current->cred.egid;
}

long sys_setuid(uid_t uid)
{
    return cred_setuid(uid);
}

long sys_setgid(gid_t gid)
{
    return cred_setgid(gid);
}

long sys_setresuid(uid_t r, uid_t e, uid_t s)
{
    return cred_setresuid(r, e, s);
}

long sys_setresgid(gid_t r, gid_t e, gid_t s)
{
    return cred_setresgid(r, e, s);
}

static long put_ids(uid_t *ur, uid_t *ue, uid_t *us, uid_t r, uid_t e, uid_t s)
{
    if (copy_to_user(ur, &r, sizeof(r)) || copy_to_user(ue, &e, sizeof(e)) || copy_to_user(us, &s, sizeof(s)))
        return -EFAULT;

    return 0;
}

long sys_getresuid(uid_t *r, uid_t *e, uid_t *s)
{
    return put_ids(r, e, s, current->cred.uid, current->cred.euid, current->cred.suid);
}

long sys_getresgid(gid_t *r, gid_t *e, gid_t *s)
{
    return put_ids(r, e, s, current->cred.gid, current->cred.egid, current->cred.sgid);
}

long sys_getgroups(int count, gid_t *ulist)
{
    const struct cred *c = &current->cred;

    if (count < 0 || (count > 0 && count < c->ngroups))
        return -EINVAL;
    if (count > 0 && copy_to_user(ulist, c->groups, (size_t) c->ngroups * sizeof(gid_t)))
        return -EFAULT;

    return c->ngroups;
}

long sys_setgroups(int count, const gid_t *ulist)
{
    gid_t groups[NGROUPS_MAX];

    if (!is_root())
        return -EPERM;
    if (count < 0 || count > NGROUPS_MAX)
        return -EINVAL;
    if (copy_from_user(groups, ulist, (size_t) count * sizeof(gid_t)))
        return -EFAULT;
    memcpy(current->cred.groups, groups, (size_t) count * sizeof(gid_t));
    current->cred.ngroups = count;

    return 0;
}

long sys_sched_yield(void)
{
    schedule();
    return 0;
}

long sys_gettid(void)
{
    return current_thread->tid;
}

long sys_thread_create(const void *uargs)
{
    struct butos_thread a;

    if (copy_from_user(&a, uargs, sizeof(a)))
        return -EFAULT;
    if ((uintptr_t) a.entry >= USER_END || (a.tid != NULL && !user_range_ok(a.tid, sizeof(int))))
        return -EFAULT;

    return thread_create((uintptr_t) a.entry, (uintptr_t) a.stack, (uintptr_t) a.tls, a.tid);
}

long sys_thread_exit(uintptr_t addr, size_t len)
{
    if (len != 0) {
        /* Its id may be in there, with nobody waiting for it */
        current_thread->clear_tid = NULL;
        mm_munmap(current->mm, addr, len);
    }
    thread_exit();
}

long sys_set_tls(uintptr_t base)
{
    thread_set_tls(base);

    return 0;
}

long sys_futex(int *addr, int op, int val, const void *udeadline, int clock)
{
    struct timespec deadline;

    if ((uintptr_t) addr % sizeof(int))
        return -EINVAL;
    switch (op) {
    case FUTEX_WAIT:
        if (udeadline != NULL && copy_from_user(&deadline, udeadline, sizeof(deadline)))
            return -EFAULT;
        return futex_wait((uintptr_t) addr, val, udeadline != NULL ? &deadline : NULL, clock);
    case FUTEX_WAKE:
        return futex_wake((uintptr_t) addr, val);
    default:
        return -ENOSYS;
    }
}
