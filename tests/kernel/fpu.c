/* x87 and SSE state is per process: two processes computing at the same time get the right results */
#include "rt.h"

static double series(double seed, int steps, int yield)
{
    double x = seed, acc = 0.0;

    for (int i = 0; i < steps; i++) {
        x = x * 1.0000001 + 0.5 / (i + 1.0);
        acc += x / (1.0 + (double) i * 0.25);
        if (yield && i % 64 == 0)
            sc0(sched_yield);
    }
    return acc;
}

static long double x87(long double seed, int steps, int yield)
{
    long double v = seed;

    for (int i = 0; i < steps; i++) {
        v = v * 1.000001L + 1.0L / (i + 3);
        if (yield && i % 64 == 0)
            sc0(sched_yield);
    }
    return v;
}

static volatile double expect_child_sse;
static volatile long double expect_child_x87;

static int child(void *arg)
{
    (void) arg;
    if (series(7.25, 20000, 1) != expect_child_sse)
        return 1;
    if (x87(3.5L, 20000, 1) != expect_child_x87)
        return 2;
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    double mine_sse = series(1.5, 20000, 0);
    long double mine_x87 = x87(-2.0L, 20000, 0);
    pid_t pids[3];

    (void) argc;
    (void) argv;
    (void) envp;

    expect_child_sse = series(7.25, 20000, 0);
    expect_child_x87 = x87(3.5L, 20000, 0);
    for (int i = 0; i < 3; i++)
        pids[i] = spawn(child, NULL);
    for (int round = 0; round < 3; round++) {
        if (series(1.5, 20000, 1) != mine_sse)
            fail("SSE result changed in round %d", round);
        if (x87(-2.0L, 20000, 1) != mine_x87)
            fail("x87 result changed in round %d", round);
    }
    for (int i = 0; i < 3; i++)
        CHECK_EQ(wait_for(pids[i]), 0);

    /* Fresh exec'd/forked state: default control words */
    {
        unsigned short cw;
        unsigned int mxcsr;

        __asm__ __volatile__ ("fnstcw %0" : "=m"(cw));
        __asm__ __volatile__ ("stmxcsr %0" : "=m"(mxcsr));
        CHECK_EQ(cw, 0x37F);
        CHECK_EQ(mxcsr & 0xFFC0, 0x1F80);
    }
    return 0;
}
