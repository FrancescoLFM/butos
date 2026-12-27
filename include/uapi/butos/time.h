#ifndef _BUTOS_TIME_H
#define _BUTOS_TIME_H

#include <butos/types.h>

#define CLOCK_REALTIME          0
#define CLOCK_MONOTONIC         1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3

/* Scheduler tick rate, the unit of clock_t (times, clock) */
#define BUTOS_HZ                100

struct timespec {
    __b_time_t  tv_sec;
    long        tv_nsec;
};

struct timeval {
    __b_time_t      tv_sec;
    __b_suseconds_t tv_usec;
};

/* Interval timers: only ITIMER_REAL, which sends SIGALRM */
#define ITIMER_REAL     0
#define ITIMER_VIRTUAL  1
#define ITIMER_PROF     2

struct itimerval {
    struct timeval it_interval;
    struct timeval it_value;
};

struct tms {
    __b_clock_t tms_utime;
    __b_clock_t tms_stime;
    __b_clock_t tms_cutime;
    __b_clock_t tms_cstime;
};

#define RUSAGE_SELF      0
#define RUSAGE_CHILDREN -1

struct rusage {
    struct timeval ru_utime;
    struct timeval ru_stime;
    long ru_maxrss;
    long ru_reserved[13];
};

#endif
