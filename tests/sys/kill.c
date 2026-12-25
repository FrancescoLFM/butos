/* kill: signal names and numbers, delivery to a child and a process group */
#include "systest.h"

static void on_usr1(int sig)
{
    (void) sig;
    _exit(42);
}

/* Child that is ready (handler installed, own group if asked) when this returns */
static pid_t spawn_waiter(int own_group)
{
    int p[2];
    pid_t pid;
    char c;

    if (pipe(p) < 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        signal(SIGUSR1, on_usr1);
        if (own_group)
            setpgid(0, 0);
        close(p[0]);
        (void) !write(p[1], "x", 1);
        close(p[1]);
        for (;;)
            pause();
    }
    close(p[1]);
    (void) !read(p[0], &c, 1);
    close(p[0]);
    return pid;
}

static int wait_status(pid_t pid)
{
    int st;

    if (waitpid(pid, &st, 0) < 0)
        return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

int main(void)
{
    char num[32];
    pid_t pid;
    int st;
    char *out;

    EXPECT_OUT("TERM\n", 0, NULL, "/bin/kill", "-l", "15");
    EXPECT_OUT("TERM\n", 0, NULL, "/bin/kill", "-l", "143");
    EXPECT_OUT("9\n", 0, NULL, "/bin/kill", "-l", "KILL");
    EXPECT_OUT("10\n", 0, NULL, "/bin/kill", "-l", "SIGUSR1");
    out = RUN(&st, "/bin/kill", "-l");
    CHECK(st == 0 && strncmp(out, "HUP INT QUIT", 12) == 0, "kill -l: [%s]", out);
    free(out);
    EXPECT_OUT("", 2, NULL, "/bin/kill", "-s", "NOPE", "1");
    EXPECT_OUT("", 1, NULL, "/bin/kill", "-0", "30999");
    EXPECT_OUT("", 1, NULL, "/bin/kill", "abc");
    EXPECT_OUT("", 0, NULL, "/bin/kill", "-0", "1");

    /* default SIGTERM */
    pid = spawn_waiter(0);
    snprintf(num, sizeof(num), "%d", (int) pid);
    EXPECT_OUT("", 0, NULL, "/bin/kill", num);
    st = wait_status(pid);
    CHECK(st == 128 + SIGTERM, "kill pid: child status %d", st);

    /* -s name, caught by a handler */
    pid = spawn_waiter(0);
    snprintf(num, sizeof(num), "%d", (int) pid);
    EXPECT_OUT("", 0, NULL, "/bin/kill", "-s", "USR1", num);
    st = wait_status(pid);
    CHECK(st == 42, "kill -s USR1: child status %d", st);

    /* -SIG and -number */
    pid = spawn_waiter(0);
    snprintf(num, sizeof(num), "%d", (int) pid);
    EXPECT_OUT("", 0, NULL, "/bin/kill", "-9", num);
    st = wait_status(pid);
    CHECK(st == 128 + SIGKILL, "kill -9: child status %d", st);

    pid = spawn_waiter(0);
    snprintf(num, sizeof(num), "%d", (int) pid);
    EXPECT_OUT("", 0, NULL, "/bin/kill", "-INT", num);
    st = wait_status(pid);
    CHECK(st == 128 + SIGINT, "kill -INT: child status %d", st);

    /* negative pid: the process group */
    pid = spawn_waiter(1);
    snprintf(num, sizeof(num), "-%d", (int) pid);
    EXPECT_OUT("", 0, NULL, "/bin/kill", "-USR1", "--", num);
    st = wait_status(pid);
    CHECK(st == 42, "kill -- -pgid: child status %d", st);
    return prog_done("kill");
}
