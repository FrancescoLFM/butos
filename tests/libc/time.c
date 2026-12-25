/* clocks, sleeping, time conversion of the current time */

#include <time.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/times.h>
#include "t.h"

static long ms_between(const struct timespec *a, const struct timespec *b)
{
    return (b->tv_sec - a->tv_sec) * 1000L + (b->tv_nsec - a->tv_nsec) / 1000000L;
}

int main(void)
{
    struct timespec a, b, req = { 0, 50000000 };
    struct timeval tv;
    struct tms tm0;
    struct tm g, l, *p;
    time_t now = time(NULL), back;
    char buf[64];
    volatile unsigned long spin;
    clock_t c0, c1;

    CHECK(now > 1577836800L, "time() after 2020: %ld", (long) now);   /* the RTC is set */
    CHECK(gettimeofday(&tv, NULL) == 0 && tv.tv_sec - now >= 0 && tv.tv_sec - now < 3 && tv.tv_usec < 1000000,
          "gettimeofday");
    CHECK(clock_gettime(CLOCK_REALTIME, &a) == 0 && a.tv_sec - now < 3, "CLOCK_REALTIME");

    CHECK(clock_gettime(CLOCK_MONOTONIC, &a) == 0, "CLOCK_MONOTONIC");
    CHECK(nanosleep(&req, NULL) == 0, "nanosleep");
    clock_gettime(CLOCK_MONOTONIC, &b);
    CHECK(ms_between(&a, &b) >= 40 && ms_between(&a, &b) < 2000, "nanosleep 50ms took %ld ms", ms_between(&a, &b));
    clock_gettime(CLOCK_MONOTONIC, &a);
    CHECK(sleep(1) == 0, "sleep");
    clock_gettime(CLOCK_MONOTONIC, &b);
    CHECK(ms_between(&a, &b) >= 900 && ms_between(&a, &b) < 3000, "sleep(1) took %ld ms", ms_between(&a, &b));
    clock_gettime(CLOCK_MONOTONIC, &a);
    usleep(20000);
    clock_gettime(CLOCK_MONOTONIC, &b);
    CHECK(ms_between(&a, &b) >= 10, "usleep took %ld ms", ms_between(&a, &b));

    c0 = clock();
    for (spin = 0; spin < 30000000UL; spin++)
        ;
    c1 = clock();
    CHECK(c0 != (clock_t) -1 && c1 >= c0, "clock %ld -> %ld", (long) c0, (long) c1);
    CHECK(times(&tm0) != (clock_t) -1, "times");

    p = gmtime_r(&now, &g);
    CHECK(p == &g && g.tm_year >= 120, "gmtime_r");
    localtime_r(&now, &l);
    CHECK(!memcmp(&g, &l, sizeof g) || (g.tm_sec == l.tm_sec && g.tm_hour == l.tm_hour), "localtime is UTC");
    back = mktime(&l);
    CHECK(back == now, "mktime(localtime(now)) %ld vs %ld", (long) back, (long) now);
    CHECK(strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &g) == 20, "strftime now: %s", buf);
    printf("now: %s\n", buf);
    CHECK(strlen(ctime(&now)) == 25, "ctime");
    return t_done("time");
}
