/*
 * Temporary /sbin/init (until the libc-based one): opens /dev/console as
 * fd 0, 1, 2, runs /bin/sh /etc/rc (or the test runner /test/run when there
 * is no shell), then respawns /bin/sh forever, reaping orphans meanwhile.
 * Raw system calls only, no libc.
 */

#include <butos/syscall_raw.h>
#include <butos/fcntl.h>
#include <butos/signal.h>
#include <butos/stat.h>
#include <butos/wait.h>
#include <butos/errno.h>
#include <butos/ioctl.h>

#define NULL ((void *) 0)

extern void sig_restorer(void);

static char **environ;

static unsigned long slen(const char *s)
{
    unsigned long n = 0;

    while (s[n])
        n++;
    return n;
}

static void say(const char *s)
{
    __syscall3(SYS_write, 2, (long) s, (long) slen(s));
}

static int exists(const char *path)
{
    struct stat st;

    return __syscall2(SYS_stat, (long) path, (long) &st) == 0;
}

static void on_sigchld(int sig)
{
    (void) sig;
}

/* Runs path with argv and waits for it, reaping any other child that exits meanwhile */
static int run(const char *path, char *const argv[])
{
    long pid = __syscall0(SYS_fork);
    int status = 0;

    if (pid < 0) {
        say("init: fork failed\n");
        return -1;
    }
    if (pid == 0) {
        /* A new session, so job control signals of the console reach it */
        __syscall0(SYS_setsid);
        /* ...with the console as its controlling terminal (init itself never has one) */
        __syscall3(SYS_ioctl, 0, TIOCSCTTY, 1);
        __syscall3(SYS_execve, (long) path, (long) argv, (long) environ);
        say("init: can't execute ");
        say(path);
        say("\n");
        __syscall1(SYS_exit, 127);
    }
    for (;;) {
        long r = __syscall3(SYS_waitpid, -1, (long) &status, 0);

        if (r == pid)
            return status;
        if (r == -ECHILD)
            return -1;
    }
}

int main(int argc, char **argv, char **envp)
{
    struct butos_sigaction sa = { 0 };
    long fd;

    (void) argc;
    (void) argv;
    environ = envp;

    fd = __syscall3(SYS_open, (long) "/dev/console", O_RDWR, 0);
    if (fd >= 0) {
        if (fd != 0)
            __syscall2(SYS_dup2, fd, 0);
        __syscall2(SYS_dup2, 0, 1);
        __syscall2(SYS_dup2, 0, 2);
        if (fd > 2)
            __syscall1(SYS_close, fd);
    }

    sa.sa_handler = on_sigchld;
    sa.sa_flags = SA_RESTORER | SA_RESTART;
    sa.sa_restorer = sig_restorer;
    __syscall3(SYS_sigaction, SIGCHLD, (long) &sa, 0);

    if (exists("/bin/sh") && exists("/etc/rc")) {
        char *rc_argv[] = { "sh", "/etc/rc", NULL };
        run("/bin/sh", rc_argv);
    } else if (exists("/test/run")) {
        char *test_argv[] = { "run", NULL };
        run("/test/run", test_argv);
    }

    if (exists("/bin/sh")) {
        char *sh_argv[] = { "-sh", NULL };

        for (;;) {
            run("/bin/sh", sh_argv);
            say("init: shell exited, restarting\n");
        }
    }

    say("init: no /bin/sh, nothing to run\n");
    for (;;) {
        int status;

        /* Adopted orphans: reap them, sleep until the next SIGCHLD */
        while (__syscall3(SYS_waitpid, -1, (long) &status, WNOHANG) > 0)
            ;
        __syscall0(SYS_pause);
    }
}
