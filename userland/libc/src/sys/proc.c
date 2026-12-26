/* Process, identity and system information calls */

#include <unistd.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <sys/resource.h>
#include <sys/reboot.h>
#include <sys/butos.h>
#include <sched.h>
#include "../internal/syscall.h"

pid_t fork(void)
{
    return __sc0(SYS_fork);
}

pid_t vfork(void)
{
    return fork();
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    return __sc3(SYS_execve, path, argv, envp);
}

void _exit(int status)
{
    for (;;)
        __syscall1(SYS_exit, status);
}

pid_t wait4(pid_t pid, int *status, int options, struct rusage *ru)
{
    return __sc4(SYS_wait4, pid, status, options, ru);
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    return __sc3(SYS_waitpid, pid, status, options);
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

pid_t wait3(int *status, int options, struct rusage *ru)
{
    return wait4(-1, status, options, ru);
}

int waitid(idtype_t type, id_t id, siginfo_t *info, int options)
{
    int st;
    pid_t pid = type == P_PID ? (pid_t) id : type == P_PGID ? -(pid_t) id : -1;
    pid_t r = waitpid(pid, &st, options & (WNOHANG | WUNTRACED | WCONTINUED));

    if (r < 0)
        return -1;
    if (info) {
        memset(info, 0, sizeof *info);
        if (r > 0) {
            info->si_signo = SIGCHLD;
            info->si_pid = r;
            if (WIFEXITED(st)) {
                info->si_code = 1;  /* CLD_EXITED */
                info->si_status = WEXITSTATUS(st);
            } else if (WIFSIGNALED(st)) {
                info->si_code = WCOREDUMP(st) ? 3 : 2;
                info->si_status = WTERMSIG(st);
            } else if (WIFSTOPPED(st)) {
                info->si_code = 5;
                info->si_status = WSTOPSIG(st);
            } else {
                info->si_code = 6;
                info->si_status = SIGCONT;
            }
        }
    }
    return 0;
}

pid_t getpid(void)
{
    return __syscall0(SYS_getpid);
}

pid_t getppid(void)
{
    return __syscall0(SYS_getppid);
}

int kill(pid_t pid, int sig)
{
    return __sc2(SYS_kill, pid, sig);
}

int killpg(pid_t pgrp, int sig)
{
    if (pgrp < 0) {
        errno = EINVAL;
        return -1;
    }
    return kill(-pgrp, sig);
}

int setpgid(pid_t pid, pid_t pgid)
{
    return __sc2(SYS_setpgid, pid, pgid);
}

pid_t getpgid(pid_t pid)
{
    return __sc1(SYS_getpgid, pid);
}

pid_t getpgrp(void)
{
    return getpgid(0);
}

int setpgrp(void)
{
    return setpgid(0, 0);
}

pid_t setsid(void)
{
    return __sc0(SYS_setsid);
}

pid_t getsid(pid_t pid)
{
    return __sc1(SYS_getsid, pid);
}

uid_t getuid(void)
{
    return __syscall0(SYS_getuid);
}

uid_t geteuid(void)
{
    return __syscall0(SYS_geteuid);
}

gid_t getgid(void)
{
    return __syscall0(SYS_getgid);
}

gid_t getegid(void)
{
    return __syscall0(SYS_getegid);
}

int setuid(uid_t uid)
{
    return __sc1(SYS_setuid, uid);
}

int setgid(gid_t gid)
{
    return __sc1(SYS_setgid, gid);
}

int seteuid(uid_t id)
{
    return setresuid((uid_t) -1, id, (uid_t) -1);
}

int setresuid(uid_t r, uid_t e, uid_t s)
{
    return __sc3(SYS_setresuid, r, e, s);
}

int getresuid(uid_t *r, uid_t *e, uid_t *s)
{
    return __sc3(SYS_getresuid, r, e, s);
}

/* The saved id follows the effective one, unless the process only goes back to the real one */
int setreuid(uid_t r, uid_t e)
{
    uid_t real, eff, saved;

    getresuid(&real, &eff, &saved);
    if (r != (uid_t) -1 || (e != (uid_t) -1 && e != real))
        saved = e != (uid_t) -1 ? e : eff;
    return setresuid(r, e, saved);
}

int setegid(gid_t id)
{
    return setresgid((gid_t) -1, id, (gid_t) -1);
}

int setresgid(gid_t r, gid_t e, gid_t s)
{
    return __sc3(SYS_setresgid, r, e, s);
}

int getresgid(gid_t *r, gid_t *e, gid_t *s)
{
    return __sc3(SYS_getresgid, r, e, s);
}

/* The saved id follows the effective one, unless the process only goes back to the real one */
int setregid(gid_t r, gid_t e)
{
    gid_t real, eff, saved;

    getresgid(&real, &eff, &saved);
    if (r != (gid_t) -1 || (e != (gid_t) -1 && e != real))
        saved = e != (gid_t) -1 ? e : eff;
    return setresgid(r, e, saved);
}

int getgroups(int size, gid_t list[])
{
    return __sc2(SYS_getgroups, size, list);
}

int setgroups(size_t size, const gid_t *list)
{
    return __sc2(SYS_setgroups, size, list);
}

int uname(struct utsname *u)
{
    return __sc1(SYS_uname, u);
}

int gethostname(char *name, size_t len)
{
    struct utsname u;
    size_t n;

    if (uname(&u) < 0)
        return -1;
    n = strlen(u.nodename) + 1;
    if (n > len) {
        errno = ENAMETOOLONG;
        if (len) {
            memcpy(name, u.nodename, len - 1);
            name[len - 1] = 0;
        }
        return -1;
    }
    memcpy(name, u.nodename, n);
    return 0;
}

int sethostname(const char *name, size_t len)
{
    return __sc2(SYS_sethostname, name, len);
}

int getdomainname(char *name, size_t len)
{
    if (len < 7) {
        errno = EINVAL;
        return -1;
    }
    strcpy(name, "(none)");
    return 0;
}

long gethostid(void)
{
    return 0;
}

int butos_reboot(int cmd, int arg)
{
    return __sc2(SYS_reboot, cmd, arg);
}

int reboot(int cmd)
{
    return butos_reboot(cmd, 0);
}

int klogctl_read(char *buf, size_t size, int clear)
{
    return __sc3(SYS_klog, buf, size, clear);
}

int butos_meminfo(struct butos_meminfo *mi)
{
    return __sc1(SYS_meminfo, mi);
}

int getrusage(int who, struct rusage *ru)
{
    return __sc2(SYS_getrusage, who, ru);
}

int getrlimit(int res, struct rlimit *rl)
{
    switch (res) {
    case RLIMIT_STACK:
        rl->rlim_cur = rl->rlim_max = 8UL << 20;
        break;
    case RLIMIT_NOFILE:
        rl->rlim_cur = rl->rlim_max = 64;
        break;
    case RLIMIT_CORE:
        rl->rlim_cur = rl->rlim_max = 0;
        break;
    default:
        if (res < 0 || res >= RLIM_NLIMITS) {
            errno = EINVAL;
            return -1;
        }
        rl->rlim_cur = rl->rlim_max = RLIM_INFINITY;
    }
    return 0;
}

int setrlimit(int res, const struct rlimit *rl)
{
    (void) rl;
    if (res < 0 || res >= RLIM_NLIMITS) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int getpriority(int which, id_t who)
{
    (void) which;
    (void) who;
    errno = 0;
    return 0;
}

int setpriority(int which, id_t who, int prio)
{
    (void) which;
    (void) who;
    (void) prio;
    return 0;
}

int nice(int inc)
{
    (void) inc;
    return 0;
}

int sched_yield(void)
{
    return __sc0(SYS_sched_yield);
}

int sched_get_priority_max(int policy)
{
    (void) policy;
    return 0;
}

int sched_get_priority_min(int policy)
{
    (void) policy;
    return 0;
}

int sched_getparam(pid_t pid, struct sched_param *p)
{
    (void) pid;
    p->sched_priority = 0;
    return 0;
}

int sched_setparam(pid_t pid, const struct sched_param *p)
{
    (void) pid;
    (void) p;
    return 0;
}

int sched_getscheduler(pid_t pid)
{
    (void) pid;
    return SCHED_OTHER;
}

int sched_setscheduler(pid_t pid, int policy, const struct sched_param *p)
{
    (void) pid;
    (void) p;
    if (policy != SCHED_OTHER) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

long __syscall(long n, ...)
{
    va_list ap;
    long a, b, c, d, e, f;

    va_start(ap, n);
    a = va_arg(ap, long);
    b = va_arg(ap, long);
    c = va_arg(ap, long);
    d = va_arg(ap, long);
    e = va_arg(ap, long);
    f = va_arg(ap, long);
    va_end(ap);
    return __syscall6(n, a, b, c, d, e, f);
}

long syscall(long n, ...)
{
    va_list ap;
    long a, b, c, d, e, f;

    va_start(ap, n);
    a = va_arg(ap, long);
    b = va_arg(ap, long);
    c = va_arg(ap, long);
    d = va_arg(ap, long);
    e = va_arg(ap, long);
    f = va_arg(ap, long);
    va_end(ap);
    return __sysret(__syscall6(n, a, b, c, d, e, f));
}
