/* sigaction with the libc restorer, masks, pending signals, alarm, kill */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "t.h"

static volatile sig_atomic_t got, depth_ok, nested;

static void on_usr1(int sig)
{
    volatile char pad[256];     /* exercise the stack of the handler */
    pad[0] = (char) sig;
    pad[255] = 1;
    got += pad[0] == SIGUSR1 && pad[255] == 1;
}

static void on_usr2(int sig)
{
    sigset_t cur;
    (void) sig;
    /* SIGUSR1 is in sa_mask: blocked while this handler runs */
    sigprocmask(SIG_SETMASK, NULL, &cur);
    depth_ok = sigismember(&cur, SIGUSR1) == 1 && sigismember(&cur, SIGUSR2) == 1;
    raise(SIGUSR1);
    nested = got;   /* still blocked: the handler has not run yet */
}

static volatile sig_atomic_t alarmed;

static void on_alarm(int sig)
{
    (void) sig;
    alarmed = 1;
}

static siginfo_t last;
static int faults;

static void on_info(int sig, siginfo_t *info, void *context)
{
    struct butos_sigcontext *c = context;

    last = *info;
    if (sig == SIGSEGV) {
        faults++;
        c->eip += 2;    /* skips the instruction of fault_at */
    }
}

/* Writes to addr with an instruction of 2 bytes */
static void fault_at(void *addr)
{
    __asm__ volatile("movb %%al, (%%ecx)" : : "a"(0), "c"(addr) : "memory");
}

static void test_siginfo(void)
{
    struct sigaction sa;
    pid_t pid;
    int st;

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_info;
    sa.sa_flags = SA_SIGINFO;
    CHECK(sigaction(SIGUSR1, &sa, NULL) == 0 && sigaction(SIGCHLD, &sa, NULL) == 0 &&
          sigaction(SIGSEGV, &sa, NULL) == 0, "sigaction SA_SIGINFO");
    CHECK(raise(SIGUSR1) == 0 && last.si_signo == SIGUSR1 && last.si_code == SI_TKILL &&
          last.si_pid == getpid() && last.si_uid == getuid(), "siginfo of raise");

    fault_at((void *) 0x10);
    CHECK(faults == 1 && last.si_code == SEGV_MAPERR && last.si_addr == (void *) 0x10,
          "fault on nothing: code %d addr %p", last.si_code, last.si_addr);
    fault_at((void *) fault_at);
    CHECK(faults == 2 && last.si_code == SEGV_ACCERR && last.si_addr == (void *) fault_at,
          "fault on the code: code %d addr %p", last.si_code, last.si_addr);

    pid = fork();
    if (pid == 0)
        _exit(7);
    CHECK(waitpid(pid, &st, 0) == pid && last.si_signo == SIGCHLD && last.si_code == CLD_EXITED &&
          last.si_pid == pid && last.si_status == 7, "siginfo of SIGCHLD: code %d status %d", last.si_code, last.si_status);
    signal(SIGCHLD, SIG_DFL);
    signal(SIGSEGV, SIG_DFL);
}

int main(void)
{
    struct sigaction sa, old;
    sigset_t set, pend;
    double x = 1.5;     /* live across handlers: the FPU state is restored */
    pid_t pid;
    int st;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_usr1;
    sigemptyset(&sa.sa_mask);
    CHECK(sigaction(SIGUSR1, &sa, &old) == 0, "sigaction");
    CHECK(old.sa_handler == SIG_DFL, "previous handler SIG_DFL");
    CHECK(raise(SIGUSR1) == 0 && got == 1, "handler ran (got %d)", (int) got);
    CHECK(kill(getpid(), SIGUSR1) == 0 && got == 2, "kill self");
    x *= 3;
    CHECK(x == 4.5, "FPU value after the handlers");

    sa.sa_handler = on_usr2;
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGUSR1);
    sigaction(SIGUSR2, &sa, NULL);
    got = 0;
    raise(SIGUSR2);
    CHECK(depth_ok, "sa_mask and the signal itself blocked in the handler");
    CHECK(nested == 0 && got == 1, "masked signal delivered after the handler (nested %d got %d)", (int) nested,
          (int) got);

    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    CHECK(sigprocmask(SIG_BLOCK, &set, NULL) == 0, "block");
    got = 0;
    raise(SIGUSR1);
    CHECK(got == 0, "blocked signal not delivered");
    CHECK(sigpending(&pend) == 0 && sigismember(&pend, SIGUSR1) == 1, "pending");
    CHECK(sigprocmask(SIG_UNBLOCK, &set, NULL) == 0 && got == 1, "delivered on unblock");

    signal(SIGUSR1, SIG_IGN);
    got = 0;
    raise(SIGUSR1);
    CHECK(got == 0, "ignored");

    signal(SIGALRM, on_alarm);
    alarm(1);
    while (!alarmed)
        pause();
    CHECK(alarmed, "SIGALRM");

    pid = fork();
    if (pid == 0) {
        for (;;)
            pause();
    }
    CHECK(kill(pid, SIGTERM) == 0, "kill child");
    CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM, "killed by SIGTERM %#x", st);

    pid = fork();
    if (pid == 0) {
        signal(SIGABRT, on_usr1);   /* abort() must still terminate */
        abort();
    }
    CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT, "abort %#x", st);

    test_siginfo();

    CHECK(sigaction(SIGKILL, &sa, NULL) == -1 && errno == EINVAL, "SIGKILL cannot be caught");
    CHECK(!strcmp(strsignal(SIGINT), "Interrupt"), "strsignal %s", strsignal(SIGINT));
    return t_done("signal");
}
