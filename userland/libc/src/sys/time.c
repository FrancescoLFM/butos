/* Clocks, sleeping and timers */

#include <unistd.h>
#include <time.h>
#include <sys/time.h>
#include <sys/times.h>
#include "../internal/syscall.h"

int clock_gettime(clockid_t clk, struct timespec *ts)
{
    return __sc2(SYS_clock_gettime, clk, ts);
}

int clock_settime(clockid_t clk, const struct timespec *ts)
{
    return __sc2(SYS_clock_settime, clk, ts);
}

int clock_getres(clockid_t clk, struct timespec *ts)
{
    if (clk < 0 || clk > CLOCK_PROCESS_CPUTIME_ID) {
        errno = EINVAL;
        return -1;
    }
    if (ts) {
        ts->tv_sec = 0;
        ts->tv_nsec = 1000000000L / BUTOS_HZ;
    }
    return 0;
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
    return __sc2(SYS_nanosleep, req, rem);
}

int clock_nanosleep(clockid_t clk, int flags, const struct timespec *req, struct timespec *rem)
{
    struct timespec rel = *req;

    if (flags & TIMER_ABSTIME) {
        struct timespec now;
        if (clock_gettime(clk, &now) < 0)
            return errno;
        rel.tv_sec -= now.tv_sec;
        rel.tv_nsec -= now.tv_nsec;
        if (rel.tv_nsec < 0) {
            rel.tv_nsec += 1000000000L;
            rel.tv_sec--;
        }
        if (rel.tv_sec < 0)
            return 0;
        rem = NULL;
    }
    return nanosleep(&rel, rem) < 0 ? errno : 0;
}

time_t time(time_t *t)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_REALTIME, &ts) < 0)
        return (time_t) -1;
    if (t)
        *t = ts.tv_sec;
    return ts.tv_sec;
}

int stime(const time_t *t)
{
    struct timespec ts;

    ts.tv_sec = *t;
    ts.tv_nsec = 0;
    return clock_settime(CLOCK_REALTIME, &ts);
}

int timespec_get(struct timespec *ts, int base)
{
    if (base != TIME_UTC || clock_gettime(CLOCK_REALTIME, ts) < 0)
        return 0;
    return base;
}

int gettimeofday(struct timeval *tv, void *tz)
{
    struct timespec ts;

    if (tz) {
        struct timezone *z = tz;
        z->tz_minuteswest = 0;
        z->tz_dsttime = 0;
    }
    if (!tv)
        return 0;
    if (clock_gettime(CLOCK_REALTIME, &ts) < 0)
        return -1;
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = ts.tv_nsec / 1000;
    return 0;
}

int settimeofday(const struct timeval *tv, const struct timezone *tz)
{
    struct timespec ts;

    (void) tz;
    if (!tv)
        return 0;
    ts.tv_sec = tv->tv_sec;
    ts.tv_nsec = tv->tv_usec * 1000;
    return clock_settime(CLOCK_REALTIME, &ts);
}

clock_t times(struct tms *buf)
{
    return __sc1(SYS_times, buf);
}

clock_t clock(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) < 0) {
        struct tms t;
        if (times(&t) == (clock_t) -1)
            return (clock_t) -1;
        return (t.tms_utime + t.tms_stime) * (CLOCKS_PER_SEC / BUTOS_HZ);
    }
    return ts.tv_sec * CLOCKS_PER_SEC + ts.tv_nsec / (1000000000L / CLOCKS_PER_SEC);
}

unsigned alarm(unsigned sec)
{
    return (unsigned) __syscall1(SYS_alarm, (long) sec);
}

int getitimer(int which, struct itimerval *v)
{
    if (which != ITIMER_REAL) {
        errno = EINVAL;
        return -1;
    }
    v->it_interval.tv_sec = v->it_interval.tv_usec = 0;
    v->it_value.tv_usec = 0;
    v->it_value.tv_sec = alarm(0);
    if (v->it_value.tv_sec)
        alarm((unsigned) v->it_value.tv_sec);
    return 0;
}

/* Only ITIMER_REAL with whole seconds (rounded up), no interval: built on alarm() */
int setitimer(int which, const struct itimerval *nv, struct itimerval *ov)
{
    unsigned sec, old;

    if (which != ITIMER_REAL) {
        errno = EINVAL;
        return -1;
    }
    sec = (unsigned) nv->it_value.tv_sec + (nv->it_value.tv_usec > 0);
    old = alarm(sec);
    if (ov) {
        ov->it_interval.tv_sec = ov->it_interval.tv_usec = 0;
        ov->it_value.tv_sec = old;
        ov->it_value.tv_usec = 0;
    }
    return 0;
}

unsigned ualarm(useconds_t value, useconds_t interval)
{
    (void) interval;
    return alarm((value + 999999) / 1000000) * 1000000;
}

int pause(void)
{
    return __sc0(SYS_pause);
}

unsigned sleep(unsigned sec)
{
    struct timespec req, rem;

    req.tv_sec = sec;
    req.tv_nsec = 0;
    if (nanosleep(&req, &rem) < 0)
        return (unsigned) rem.tv_sec + (rem.tv_nsec > 0);
    return 0;
}

int usleep(useconds_t usec)
{
    struct timespec req;

    req.tv_sec = usec / 1000000;
    req.tv_nsec = (long) (usec % 1000000) * 1000;
    return nanosleep(&req, NULL);
}
