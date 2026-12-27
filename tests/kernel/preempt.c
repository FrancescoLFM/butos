/* Preemptive scheduling: busy loops in other processes don't starve this one; CPU time accounting */
#include "rt.h"

static int spin(void *arg)
{
    (void) arg;
    for (;;)
        __asm__ __volatile__ ("" ::: "memory");
    return 0;
}

static int spin_for(void *arg)
{
    long end = now_ms() + (long) arg;

    while (now_ms() < end)
        ;
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    pid_t a, b;
    int status;
    long start;
    struct rusage ru;
    struct tms t;

    (void) argc;
    (void) argv;
    (void) envp;

    a = spawn(spin, NULL);
    b = spawn(spin, NULL);
    /* This process spins too: it only gets here again if the timer preempts the others */
    start = now_ms();
    while (now_ms() - start < 300)
        ;
    sleep_ms(50);
    CHECK_EQ(sc2(kill, a, SIGKILL), 0);
    CHECK_EQ(sc2(kill, b, SIGKILL), 0);
    status = wait_for(a);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    status = wait_for(b);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);

    /* The child's CPU time shows up in wait4's rusage and in times() */
    a = spawn(spin_for, (void *) 300);
    status = 0;
    CHECK_EQ(sc4(wait4, a, &status, 0, &ru), a);
    CHECK_EQ(status, 0);
    CHECK(ru.ru_utime.tv_sec * 1000 + ru.ru_utime.tv_usec / 1000 + ru.ru_stime.tv_sec * 1000 +
          ru.ru_stime.tv_usec / 1000 >= 200);
    CHECK(sc1(times, &t) > 0);
    CHECK(t.tms_cutime + t.tms_cstime >= 20);
    /* This process shared the CPU with two spinners for 300 ms */
    CHECK(t.tms_utime + t.tms_stime >= 5);

    CHECK_EQ(sc0(sched_yield), 0);
    return 0;
}
