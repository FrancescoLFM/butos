/* nanosleep, alarm, clocks */
#include "rt.h"

static volatile int alarms;

static void on_alarm(int sig)
{
    if (sig == SIGALRM)
        alarms++;
}

int main(int argc, char **argv, char **envp)
{
    struct timespec ts, rem, rt1, rt2;
    long start, elapsed;

    (void) argc;
    (void) argv;
    (void) envp;

    start = now_ms();
    ts.tv_sec = 0;
    ts.tv_nsec = 200 * 1000000L;
    CHECK_EQ(sc2(nanosleep, &ts, NULL), 0);
    elapsed = now_ms() - start;
    CHECK(elapsed >= 200 && elapsed < 600);

    ts.tv_nsec = 1000000000L;
    CHECK_EQ(sc2(nanosleep, &ts, NULL), -EINVAL);
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    CHECK_EQ(sc2(nanosleep, &ts, NULL), 0);

    /* alarm + pause */
    CHECK_EQ(sig_handle(SIGALRM, on_alarm, 0), 0);
    start = now_ms();
    CHECK_EQ(sc1(alarm, 1), 0);
    CHECK_EQ(sc0(pause), -EINTR);
    elapsed = now_ms() - start;
    CHECK_EQ(alarms, 1);
    CHECK(elapsed >= 900 && elapsed < 1600);

    /* An interval timer */
    {
        struct itimerval v = { { 0, 20000 }, { 0, 50000 } }, old;

        alarms = 0;
        CHECK_EQ(sc3(setitimer, ITIMER_REAL, &v, 0), 0);
        while (alarms < 5)
            sc0(pause);
        CHECK_EQ(sc2(getitimer, ITIMER_REAL, &old), 0);
        CHECK_EQ(old.it_interval.tv_usec, 20000);
        CHECK(old.it_value.tv_sec == 0 && old.it_value.tv_usec > 0 && old.it_value.tv_usec <= 20000);
        v.it_value.tv_usec = 0;
        CHECK_EQ(sc3(setitimer, ITIMER_REAL, &v, &old), 0);
        CHECK_EQ(sc2(getitimer, ITIMER_REAL, &old), 0);
        CHECK(old.it_value.tv_sec == 0 && old.it_value.tv_usec == 0 && old.it_interval.tv_usec == 0);
        v.it_value.tv_usec = 1000000;
        CHECK_EQ(sc3(setitimer, ITIMER_REAL, &v, 0), -EINVAL);
        CHECK_EQ(sc3(setitimer, ITIMER_PROF, &v, 0), -EINVAL);
        alarms = 1;
    }

    /* alarm returns the seconds left, 0 cancels */
    CHECK_EQ(sc1(alarm, 5), 0);
    CHECK_EQ(sc1(alarm, 0), 5);

    /* A signal interrupts nanosleep, which reports the time left */
    sc1(alarm, 1);
    ts.tv_sec = 3;
    ts.tv_nsec = 0;
    start = now_ms();
    CHECK_EQ(sc2(nanosleep, &ts, &rem), -EINTR);
    CHECK_EQ(alarms, 2);
    CHECK(rem.tv_sec >= 1 && rem.tv_sec <= 2);
    CHECK(now_ms() - start < 1600);

    /* Clocks */
    CHECK_EQ(sc2(clock_gettime, CLOCK_REALTIME, &rt1), 0);
    CHECK(rt1.tv_sec > 1577836800);   /* after 2020 */
    CHECK(rt1.tv_nsec >= 0 && rt1.tv_nsec < 1000000000L);
    CHECK_EQ(sc2(clock_gettime, CLOCK_MONOTONIC, &rt1), 0);
    sleep_ms(30);
    CHECK_EQ(sc2(clock_gettime, CLOCK_MONOTONIC, &rt2), 0);
    CHECK(rt2.tv_sec > rt1.tv_sec || (rt2.tv_sec == rt1.tv_sec && rt2.tv_nsec > rt1.tv_nsec));
    CHECK_EQ(sc2(clock_gettime, 99, &rt1), -EINVAL);
    CHECK_EQ(sc2(clock_gettime, CLOCK_PROCESS_CPUTIME_ID, &rt1), 0);

    /* clock_settime moves REALTIME only */
    CHECK_EQ(sc2(clock_gettime, CLOCK_REALTIME, &rt1), 0);
    rt2 = rt1;
    rt2.tv_sec += 3600;
    CHECK_EQ(sc2(clock_settime, CLOCK_REALTIME, &rt2), 0);
    CHECK_EQ(sc2(clock_gettime, CLOCK_REALTIME, &rt2), 0);
    CHECK(rt2.tv_sec >= rt1.tv_sec + 3600 && rt2.tv_sec <= rt1.tv_sec + 3602);
    rt2.tv_sec -= 3600;
    CHECK_EQ(sc2(clock_settime, CLOCK_REALTIME, &rt2), 0);
    CHECK_EQ(sc2(clock_settime, CLOCK_MONOTONIC, &rt2), -EINVAL);
    return 0;
}
