#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <proc/exec.h>
#include <arch/uaccess.h>
#include <libs/string.h>
#include <butos/errno.h>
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

/* Single user system: everything runs as root */
long sys_getuid(void)
{
    return 0;
}

long sys_setuid(unsigned int uid)
{
    return uid == 0 ? 0 : -EPERM;
}

long sys_sched_yield(void)
{
    schedule();
    return 0;
}
