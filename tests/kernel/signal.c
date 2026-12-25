/* Signal handlers, sigreturn, masks, pending, sigsuspend, SA_RESETHAND, SA_RESTART, kill semantics, SIGCHLD */
#include "rt.h"

static volatile int got, last_sig, nested, chld;

static void handler(int sig)
{
    got++;
    last_sig = sig;
}

static void on_chld(int sig)
{
    (void) sig;
    chld++;
}

static void nesting(int sig)
{
    (void) sig;
    if (nested++ == 0)
        sc2(kill, sc0(getpid), SIGUSR2);
    /* SIGUSR2 is in sa_mask: it can't nest */
    CHECK_EQ(nested, 1);
}

static int wait_signal(void *arg)
{
    (void) arg;
    for (;;)
        sc0(pause);
    return 1;
}

static int child_ignores(void *arg)
{
    struct butos_sigaction sa;

    (void) arg;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = BUTOS_SIG_IGN;
    sc3(sigaction, SIGTERM, &sa, 0);
    sc2(kill, sc0(getpid), SIGTERM);
    return 5;
}

static int write_later(void *arg)
{
    sleep_ms(300);
    write_full((int) (long) arg, "x", 1);
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    unsigned long set, old;
    int status;
    pid_t pid;
    struct butos_sigaction sa;

    (void) argc;
    (void) argv;
    (void) envp;

    /* Plain delivery and return through sigreturn: locals survive */
    {
        volatile long a = 0x11111111, b = 0x22222222, c = 0x33333333;

        CHECK_EQ(sig_handle(SIGUSR1, handler, 0), 0);
        CHECK_EQ(sc2(kill, sc0(getpid), SIGUSR1), 0);
        CHECK_EQ(got, 1);
        CHECK_EQ(last_sig, SIGUSR1);
        CHECK(a == 0x11111111 && b == 0x22222222 && c == 0x33333333);
    }

    /* Blocked signals stay pending until unblocked */
    set = BUTOS_SIGMASK(SIGUSR1);
    CHECK_EQ(sc3(sigprocmask, SIG_BLOCK, &set, &old), 0);
    CHECK_EQ(old, 0);
    sc2(kill, sc0(getpid), SIGUSR1);
    CHECK_EQ(got, 1);
    set = 0;
    CHECK_EQ(sc1(sigpending, &set), 0);
    CHECK(set & BUTOS_SIGMASK(SIGUSR1));
    set = BUTOS_SIGMASK(SIGUSR1);
    CHECK_EQ(sc3(sigprocmask, SIG_UNBLOCK, &set, 0), 0);
    CHECK_EQ(got, 2);

    /* SIGKILL and SIGSTOP can't be blocked or caught */
    set = BUTOS_SIGMASK(SIGKILL) | BUTOS_SIGMASK(SIGSTOP);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, &set, 0), 0);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, 0, &old), 0);
    CHECK_EQ(old, 0);
    CHECK_EQ(sig_handle(SIGKILL, handler, 0), -EINVAL);
    CHECK_EQ(sig_handle(SIGSTOP, handler, 0), -EINVAL);
    CHECK_EQ(sig_handle(0, handler, 0), -EINVAL);
    CHECK_EQ(sig_handle(BUTOS_NSIG, handler, 0), -EINVAL);

    /* sa_mask blocks during the handler */
    memset(&sa, 0, sizeof(sa));
    {
        extern void rt_restorer(void);
        sa.sa_handler = nesting;
        sa.sa_mask = BUTOS_SIGMASK(SIGUSR2);
        sa.sa_flags = SA_RESTORER;
        sa.sa_restorer = rt_restorer;
        CHECK_EQ(sc3(sigaction, SIGUSR1, &sa, 0), 0);
    }
    CHECK_EQ(sig_handle(SIGUSR2, handler, 0), 0);
    got = 0;
    sc2(kill, sc0(getpid), SIGUSR1);
    CHECK_EQ(nested, 1);
    CHECK_EQ(got, 1);
    CHECK_EQ(last_sig, SIGUSR2);

    /* SA_RESETHAND: the second one takes the default action (SIGURG: ignore) */
    got = 0;
    CHECK_EQ(sig_handle(SIGURG, handler, SA_RESETHAND), 0);
    sc2(kill, sc0(getpid), SIGURG);
    sc2(kill, sc0(getpid), SIGURG);
    CHECK_EQ(got, 1);
    memset(&sa, 0, sizeof(sa));
    CHECK_EQ(sc3(sigaction, SIGURG, 0, &sa), 0);
    CHECK(sa.sa_handler == BUTOS_SIG_DFL);

    /* sigsuspend atomically unblocks and waits */
    got = 0;
    CHECK_EQ(sig_handle(SIGALRM, handler, 0), 0);
    set = BUTOS_SIGMASK(SIGALRM);
    sc3(sigprocmask, SIG_BLOCK, &set, 0);
    sc1(alarm, 1);
    set = 0;
    CHECK_EQ(sc1(sigsuspend, &set), -EINTR);
    CHECK_EQ(got, 1);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, 0, &old), 0);
    CHECK_EQ(old, BUTOS_SIGMASK(SIGALRM));
    set = 0;
    sc3(sigprocmask, SIG_SETMASK, &set, 0);

    /* Default actions: terminate, kill */
    pid = spawn(wait_signal, NULL);
    sleep_ms(50);
    CHECK_EQ(sc2(kill, pid, SIGTERM), 0);
    status = wait_for(pid);
    CHECK(WIFSIGNALED(status));
    CHECK_EQ(WTERMSIG(status), SIGTERM);
    pid = spawn(wait_signal, NULL);
    CHECK_EQ(sc2(kill, pid, SIGKILL), 0);
    status = wait_for(pid);
    CHECK_EQ(WTERMSIG(status), SIGKILL);
    status = wait_for(spawn(child_ignores, NULL));
    CHECK_EQ(WEXITSTATUS(status), 5);

    /* kill: errors, signal 0, process groups */
    CHECK_EQ(sc2(kill, sc0(getpid), 0), 0);
    CHECK_EQ(sc2(kill, 30000, 0), -ESRCH);
    CHECK_EQ(sc2(kill, sc0(getpid), 99), -EINVAL);
    pid = spawn(wait_signal, NULL);
    CHECK_EQ(sc2(setpgid, pid, pid), 0);
    CHECK_EQ(sc1(getpgid, pid), pid);
    CHECK_EQ(sc2(kill, -pid, SIGKILL), 0);
    status = wait_for(pid);
    CHECK_EQ(WTERMSIG(status), SIGKILL);

    /* SIGCHLD reaches the parent when a child exits */
    chld = 0;
    CHECK_EQ(sig_handle(SIGCHLD, on_chld, SA_RESTART), 0);
    pid = spawn(wait_signal, NULL);
    sc2(kill, pid, SIGKILL);
    wait_for(pid);
    CHECK(chld >= 1);

    /* SA_RESTART: a blocking read is restarted after the handler */
    {
        int fds[2];
        char c = 0;

        got = 0;
        CHECK_EQ(sc1(pipe, fds), 0);
        CHECK_EQ(sig_handle(SIGALRM, handler, SA_RESTART), 0);
        pid = spawn(write_later, (void *) (long) fds[1]);
        /* A child signals while read blocks; with SA_RESTART read goes on and gets the byte */
        {
            pid_t k = sc0(fork);

            if (k == 0) {
                sleep_ms(100);
                sc2(kill, sc0(getppid), SIGALRM);
                rt_exit(0);
            }
            CHECK_EQ(sc3(read, fds[0], &c, 1), 1);
            CHECK_EQ(c, 'x');
            CHECK_EQ(got, 1);
            wait_for(k);
        }
        wait_for(pid);

        /* Without SA_RESTART the read fails with EINTR */
        got = 0;
        CHECK_EQ(sig_handle(SIGALRM, handler, 0), 0);
        {
            pid_t k = sc0(fork);
            if (k == 0) {
                sleep_ms(100);
                sc2(kill, sc0(getppid), SIGALRM);
                rt_exit(0);
            }
            CHECK_EQ(sc3(read, fds[0], &c, 1), -EINTR);
            CHECK_EQ(got, 1);
            wait_for(k);
        }
        sc1(close, fds[0]);
        sc1(close, fds[1]);
    }
    return 0;
}
