#ifndef _TIME_H
#define _TIME_H

#include <features.h>
#include <stddef.h>
#include <sys/types.h>
#include <butos/time.h>

__BEGIN_DECLS

#define CLOCKS_PER_SEC  1000000L
#define TIMER_ABSTIME   1
#define TIME_UTC        1

struct tm {
    int     tm_sec;
    int     tm_min;
    int     tm_hour;
    int     tm_mday;
    int     tm_mon;
    int     tm_year;
    int     tm_wday;
    int     tm_yday;
    int     tm_isdst;
    long    tm_gmtoff;
    const char *tm_zone;
};

struct itimerspec {
    struct timespec it_interval;
    struct timespec it_value;
};

extern char *tzname[2];
extern long timezone;
extern int daylight;
extern int getdate_err;

clock_t clock(void);
time_t  time(time_t *);
double  difftime(time_t, time_t);
time_t  mktime(struct tm *);
time_t  timegm(struct tm *);
time_t  timelocal(struct tm *);
struct tm *gmtime(const time_t *);
struct tm *gmtime_r(const time_t *__b_restrict, struct tm *__b_restrict);
struct tm *localtime(const time_t *);
struct tm *localtime_r(const time_t *__b_restrict, struct tm *__b_restrict);
char   *asctime(const struct tm *);
char   *asctime_r(const struct tm *__b_restrict, char *__b_restrict);
char   *ctime(const time_t *);
char   *ctime_r(const time_t *, char *);
size_t  strftime(char *__b_restrict, size_t, const char *__b_restrict, const struct tm *__b_restrict);
char   *strptime(const char *__b_restrict, const char *__b_restrict, struct tm *__b_restrict);
void    tzset(void);
int     nanosleep(const struct timespec *, struct timespec *);
int     clock_gettime(clockid_t, struct timespec *);
int     clock_settime(clockid_t, const struct timespec *);
int     clock_getres(clockid_t, struct timespec *);
int     clock_nanosleep(clockid_t, int, const struct timespec *, struct timespec *);
int     timespec_get(struct timespec *, int);
int     stime(const time_t *);

__END_DECLS

#endif
