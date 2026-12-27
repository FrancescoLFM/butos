/* Calendar time: conversions, formatting and parsing (UTC only, TZ ignored) */

#include <time.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <langinfo.h>
#include "../internal/libc.h"

char *tzname[2] = { "UTC", "UTC" };
long timezone;
int daylight;
int getdate_err;

static const char *const wday_name[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};
static const char *const mon_name[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};

/* Days since 1970-01-01 of a proleptic Gregorian date (month 1..12) */
static long long days_from_civil(long long y, int m, int d)
{
    long long era, yoe, doy, doe;

    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int is_leap(long long y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

long long __tm_to_secs(const struct tm *tm)
{
    long long year = (long long) tm->tm_year + 1900;
    long long mon = tm->tm_mon;
    long long days;

    /* normalize the month first, the rest carries through the seconds */
    year += mon / 12;
    mon %= 12;
    if (mon < 0) {
        mon += 12;
        year--;
    }
    days = days_from_civil(year, (int) mon + 1, 1) + tm->tm_mday - 1;
    return days * 86400 + (long long) tm->tm_hour * 3600 + (long long) tm->tm_min * 60 + tm->tm_sec;
}

int __secs_to_tm(long long t, struct tm *tm)
{
    long long days = t / 86400, rem = t % 86400;
    long long z, era, doe, yoe, y, doy, mp, d, m;

    if (rem < 0) {
        rem += 86400;
        days--;
    }
    tm->tm_hour = (int) (rem / 3600);
    tm->tm_min = (int) (rem / 60 % 60);
    tm->tm_sec = (int) (rem % 60);
    tm->tm_wday = (int) ((days % 7 + 11) % 7);  /* 1970-01-01 was a Thursday */

    z = days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    if (y - 1900 > INT_MAX || y - 1900 < INT_MIN)
        return -1;
    tm->tm_year = (int) (y - 1900);
    tm->tm_mon = (int) (m - 1);
    tm->tm_mday = (int) d;
    tm->tm_yday = (int) (days - days_from_civil(y, 1, 1));
    tm->tm_isdst = 0;
    tm->tm_gmtoff = 0;
    tm->tm_zone = "UTC";
    return 0;
}

struct tm *gmtime_r(const time_t *restrict t, struct tm *restrict tm)
{
    if (__secs_to_tm(*t, tm) < 0) {
        errno = EOVERFLOW;
        return NULL;
    }
    return tm;
}

struct tm *gmtime(const time_t *t)
{
    static struct tm tm;
    return gmtime_r(t, &tm);
}

struct tm *localtime_r(const time_t *restrict t, struct tm *restrict tm)
{
    return gmtime_r(t, tm);
}

struct tm *localtime(const time_t *t)
{
    static struct tm tm;
    return gmtime_r(t, &tm);
}

time_t timegm(struct tm *tm)
{
    long long t = __tm_to_secs(tm);
    struct tm n;

    if (__secs_to_tm(t, &n) < 0 || t != (time_t) t) {
        errno = EOVERFLOW;
        return (time_t) -1;
    }
    *tm = n;
    return (time_t) t;
}

time_t mktime(struct tm *tm)
{
    return timegm(tm);
}

time_t timelocal(struct tm *tm)
{
    return timegm(tm);
}

double difftime(time_t a, time_t b)
{
    return (double) a - (double) b;
}

void tzset(void)
{
}

char *asctime_r(const struct tm *restrict tm, char *restrict buf)
{
    snprintf(buf, 26, "%.3s %.3s%3d %.2d:%.2d:%.2d %d\n",
             (unsigned) tm->tm_wday < 7 ? wday_name[tm->tm_wday] : "???",
             (unsigned) tm->tm_mon < 12 ? mon_name[tm->tm_mon] : "???",
             tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, 1900 + tm->tm_year);
    return buf;
}

char *asctime(const struct tm *tm)
{
    static char buf[32];
    return asctime_r(tm, buf);
}

char *ctime_r(const time_t *t, char *buf)
{
    struct tm tm;
    if (!localtime_r(t, &tm))
        return NULL;
    return asctime_r(&tm, buf);
}

char *ctime(const time_t *t)
{
    struct tm *tm = localtime(t);
    return tm ? asctime(tm) : NULL;
}

/* ISO 8601 week-based year and week number */
static int iso_week(const struct tm *tm, int *year)
{
    int y = tm->tm_year + 1900;
    int wday = (tm->tm_wday + 6) % 7;     /* Monday = 0 */
    int week = (tm->tm_yday - wday + 10) / 7;

    if (week < 1) {
        int py = y - 1;
        int pdays = 365 + is_leap(py);
        int pyday = tm->tm_yday + pdays;
        week = (pyday - wday + 10) / 7;
        y = py;
    } else if (week == 53) {
        int days = 365 + is_leap(y);
        /* the week belongs to next year if Thursday falls there */
        if (tm->tm_yday - wday + 3 >= days) {
            week = 1;
            y++;
        }
    }
    *year = y;
    return week;
}

size_t strftime(char *restrict s, size_t max, const char *restrict fmt, const struct tm *restrict tm)
{
    size_t n = 0;
    char tmp[64];

    if (!max)
        return 0;
    for (; *fmt; fmt++) {
        const char *ins = tmp;
        size_t len;
        int pad = '0', width = 0;
        char flag = 0;

        if (*fmt != '%') {
            if (n + 1 >= max)
                return 0;
            s[n++] = *fmt;
            continue;
        }
        fmt++;
        if (*fmt == '_' || *fmt == '-' || *fmt == '0' || *fmt == '^' || *fmt == '#') {
            flag = *fmt;
            fmt++;
        }
        while (isdigit((unsigned char) *fmt))
            width = width * 10 + (*fmt++ - '0');
        if (*fmt == 'E' || *fmt == 'O')
            fmt++;
        tmp[0] = 0;
        switch (*fmt) {
        case 'a':
            ins = (unsigned) tm->tm_wday < 7 ? nl_langinfo(ABDAY_1 + tm->tm_wday) : "?";
            break;
        case 'A':
            ins = (unsigned) tm->tm_wday < 7 ? nl_langinfo(DAY_1 + tm->tm_wday) : "?";
            break;
        case 'b':
        case 'h':
            ins = (unsigned) tm->tm_mon < 12 ? nl_langinfo(ABMON_1 + tm->tm_mon) : "?";
            break;
        case 'B':
            ins = (unsigned) tm->tm_mon < 12 ? nl_langinfo(MON_1 + tm->tm_mon) : "?";
            break;
        case 'c':
            strftime(tmp, sizeof tmp, nl_langinfo(D_T_FMT), tm);
            break;
        case 'C':
            snprintf(tmp, sizeof tmp, "%02d", (tm->tm_year + 1900) / 100);
            break;
        case 'd':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_mday);
            break;
        case 'D':
            strftime(tmp, sizeof tmp, "%m/%d/%y", tm);
            break;
        case 'e':
            snprintf(tmp, sizeof tmp, "%2d", tm->tm_mday);
            pad = ' ';
            break;
        case 'F':
            strftime(tmp, sizeof tmp, "%Y-%m-%d", tm);
            break;
        case 'g':
        case 'G': {
            int y;
            iso_week(tm, &y);
            if (*fmt == 'g')
                snprintf(tmp, sizeof tmp, "%02d", ((y % 100) + 100) % 100);
            else
                snprintf(tmp, sizeof tmp, "%d", y);
            break;
        }
        case 'H':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_hour);
            break;
        case 'I':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_hour % 12 ? tm->tm_hour % 12 : 12);
            break;
        case 'j':
            snprintf(tmp, sizeof tmp, "%03d", tm->tm_yday + 1);
            break;
        case 'k':
            snprintf(tmp, sizeof tmp, "%2d", tm->tm_hour);
            pad = ' ';
            break;
        case 'l':
            snprintf(tmp, sizeof tmp, "%2d", tm->tm_hour % 12 ? tm->tm_hour % 12 : 12);
            pad = ' ';
            break;
        case 'm':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_mon + 1);
            break;
        case 'M':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_min);
            break;
        case 'n':
            ins = "\n";
            break;
        case 'p':
            ins = nl_langinfo(tm->tm_hour < 12 ? AM_STR : PM_STR);
            break;
        case 'P':
            ins = tm->tm_hour < 12 ? "am" : "pm";
            break;
        case 'r':
            strftime(tmp, sizeof tmp, nl_langinfo(T_FMT_AMPM), tm);
            break;
        case 'R':
            strftime(tmp, sizeof tmp, "%H:%M", tm);
            break;
        case 's':
            snprintf(tmp, sizeof tmp, "%lld", __tm_to_secs(tm));
            break;
        case 'S':
            snprintf(tmp, sizeof tmp, "%02d", tm->tm_sec);
            break;
        case 't':
            ins = "\t";
            break;
        case 'T':
            strftime(tmp, sizeof tmp, "%H:%M:%S", tm);
            break;
        case 'u':
            snprintf(tmp, sizeof tmp, "%d", tm->tm_wday ? tm->tm_wday : 7);
            break;
        case 'U':
            snprintf(tmp, sizeof tmp, "%02d", (tm->tm_yday + 7 - tm->tm_wday) / 7);
            break;
        case 'V': {
            int y;
            snprintf(tmp, sizeof tmp, "%02d", iso_week(tm, &y));
            break;
        }
        case 'w':
            snprintf(tmp, sizeof tmp, "%d", tm->tm_wday);
            break;
        case 'W':
            snprintf(tmp, sizeof tmp, "%02d", (tm->tm_yday + 7 - (tm->tm_wday + 6) % 7) / 7);
            break;
        case 'x':
            strftime(tmp, sizeof tmp, nl_langinfo(D_FMT), tm);
            break;
        case 'X':
            strftime(tmp, sizeof tmp, nl_langinfo(T_FMT), tm);
            break;
        case 'y':
            snprintf(tmp, sizeof tmp, "%02d", ((tm->tm_year + 1900) % 100 + 100) % 100);
            break;
        case 'Y':
            snprintf(tmp, sizeof tmp, "%d", tm->tm_year + 1900);
            break;
        case 'z': {
            long off = tm->tm_gmtoff;
            snprintf(tmp, sizeof tmp, "%c%02ld%02ld", off < 0 ? '-' : '+',
                     (off < 0 ? -off : off) / 3600, (off < 0 ? -off : off) / 60 % 60);
            break;
        }
        case 'Z':
            ins = tm->tm_zone ? tm->tm_zone : "UTC";
            break;
        case '%':
            ins = "%";
            break;
        case 0:
            fmt--;
            ins = "%";
            break;
        default:
            snprintf(tmp, sizeof tmp, "%%%c", *fmt);
            break;
        }
        len = strlen(ins);
        /* flags: '-' no padding, '_' spaces, '0' zeros, '^' upper case */
        if (flag == '-' && ins == tmp) {
            while (len > 1 && (tmp[0] == '0' || tmp[0] == ' ')) {
                memmove(tmp, tmp + 1, len);
                len--;
            }
        } else if ((flag == '_' || flag == '0') && ins == tmp) {
            size_t i;
            for (i = 0; i + 1 < len && (tmp[i] == '0' || tmp[i] == ' '); i++)
                tmp[i] = flag == '_' ? ' ' : '0';
        }
        (void) pad;
        if (width > (int) len && ins == tmp && width < (int) sizeof tmp) {
            char fill = flag == '_' ? ' ' : (flag == '0' || isdigit((unsigned char) tmp[0]) || tmp[0] == '-' || tmp[0] == '+') ? '0' : ' ';
            memmove(tmp + (width - (int) len), tmp, len + 1);
            memset(tmp, fill, (size_t) width - len);
            len = (size_t) width;
        }
        if (n + len >= max)
            return 0;
        if (flag == '^') {
            size_t i;
            for (i = 0; i < len; i++)
                s[n + i] = (char) toupper((unsigned char) ins[i]);
        } else
            memcpy(s + n, ins, len);
        n += len;
    }
    s[n] = 0;
    return n;
}

/* ---- strptime ---- */

static int read_int(const char **sp, int min, int max, int digits, int *out)
{
    const char *s = *sp;
    int v = 0, n = 0, neg = 0;

    while (isspace((unsigned char) *s))
        s++;
    if (*s == '-' || *s == '+') {
        if (min >= 0)
            return 0;
        neg = *s++ == '-';
    }
    while (n < digits && isdigit((unsigned char) *s)) {
        v = v * 10 + (*s++ - '0');
        n++;
    }
    if (!n)
        return 0;
    if (neg)
        v = -v;
    if (v < min || v > max)
        return 0;
    *out = v;
    *sp = s;
    return 1;
}

static int read_name(const char **sp, const char *const *names, int count, int *out)
{
    int i;

    for (i = 0; i < count; i++) {
        size_t full = strlen(names[i]);
        if (!strncasecmp(*sp, names[i], full)) {
            *sp += full;
            *out = i;
            return 1;
        }
        if (!strncasecmp(*sp, names[i], 3)) {
            *sp += 3;
            *out = i;
            return 1;
        }
    }
    return 0;
}

char *strptime(const char *restrict str, const char *restrict fmt, struct tm *restrict tm)
{
    const char *s = str;
    int v, century = -1, yy = -1, pm = -1;

    for (; *fmt; fmt++) {
        if (isspace((unsigned char) *fmt)) {
            while (isspace((unsigned char) *s))
                s++;
            continue;
        }
        if (*fmt != '%') {
            if (*s++ != *fmt)
                return NULL;
            continue;
        }
        fmt++;
        if (*fmt == 'E' || *fmt == 'O')
            fmt++;
        switch (*fmt) {
        case 'a':
        case 'A':
            while (isspace((unsigned char) *s))
                s++;
            if (!read_name(&s, wday_name, 7, &tm->tm_wday))
                return NULL;
            break;
        case 'b':
        case 'B':
        case 'h':
            while (isspace((unsigned char) *s))
                s++;
            if (!read_name(&s, mon_name, 12, &tm->tm_mon))
                return NULL;
            break;
        case 'C':
            if (!read_int(&s, 0, 99, 2, &century))
                return NULL;
            break;
        case 'd':
        case 'e':
            if (!read_int(&s, 1, 31, 2, &tm->tm_mday))
                return NULL;
            break;
        case 'D':
            if (!(s = strptime(s, "%m/%d/%y", tm)))
                return NULL;
            break;
        case 'F':
            if (!(s = strptime(s, "%Y-%m-%d", tm)))
                return NULL;
            break;
        case 'H':
        case 'k':
            if (!read_int(&s, 0, 23, 2, &tm->tm_hour))
                return NULL;
            break;
        case 'I':
        case 'l':
            if (!read_int(&s, 1, 12, 2, &v))
                return NULL;
            tm->tm_hour = v % 12;
            break;
        case 'j':
            if (!read_int(&s, 1, 366, 3, &v))
                return NULL;
            tm->tm_yday = v - 1;
            break;
        case 'm':
            if (!read_int(&s, 1, 12, 2, &v))
                return NULL;
            tm->tm_mon = v - 1;
            break;
        case 'M':
            if (!read_int(&s, 0, 59, 2, &tm->tm_min))
                return NULL;
            break;
        case 'n':
        case 't':
            while (isspace((unsigned char) *s))
                s++;
            break;
        case 'p':
            while (isspace((unsigned char) *s))
                s++;
            if (!strncasecmp(s, "AM", 2))
                pm = 0;
            else if (!strncasecmp(s, "PM", 2))
                pm = 1;
            else
                return NULL;
            s += 2;
            break;
        case 'r':
            if (!(s = strptime(s, "%I:%M:%S %p", tm)))
                return NULL;
            break;
        case 'R':
            if (!(s = strptime(s, "%H:%M", tm)))
                return NULL;
            break;
        case 's': {
            char *end;
            long long t = strtoll(s, &end, 10);
            time_t tt = (time_t) t;
            if (end == s)
                return NULL;
            s = end;
            gmtime_r(&tt, tm);
            break;
        }
        case 'S':
            if (!read_int(&s, 0, 61, 2, &tm->tm_sec))
                return NULL;
            break;
        case 'T':
            if (!(s = strptime(s, "%H:%M:%S", tm)))
                return NULL;
            break;
        case 'u':
            if (!read_int(&s, 1, 7, 1, &v))
                return NULL;
            tm->tm_wday = v % 7;
            break;
        case 'w':
            if (!read_int(&s, 0, 6, 1, &tm->tm_wday))
                return NULL;
            break;
        case 'U':
        case 'W':
        case 'V':
            if (!read_int(&s, 0, 53, 2, &v))
                return NULL;
            break;
        case 'y':
            if (!read_int(&s, 0, 99, 2, &yy))
                return NULL;
            tm->tm_year = yy < 69 ? yy + 100 : yy;
            break;
        case 'Y':
            if (!read_int(&s, -100000, 100000, 6, &v))
                return NULL;
            tm->tm_year = v - 1900;
            break;
        case 'z': {
            int sign, hh, mm;
            while (isspace((unsigned char) *s))
                s++;
            if (*s == 'Z') {
                s++;
                tm->tm_gmtoff = 0;
                break;
            }
            if (*s != '+' && *s != '-')
                return NULL;
            sign = *s++ == '-' ? -1 : 1;
            if (!read_int(&s, 0, 99, 2, &hh))
                return NULL;
            if (*s == ':')
                s++;
            if (!read_int(&s, 0, 59, 2, &mm))
                mm = 0;
            tm->tm_gmtoff = sign * (hh * 3600 + mm * 60);
            break;
        }
        case 'Z':
            while (isalpha((unsigned char) *s))
                s++;
            break;
        case '%':
            if (*s++ != '%')
                return NULL;
            break;
        default:
            return NULL;
        }
    }
    if (century >= 0)
        tm->tm_year = century * 100 + (yy >= 0 ? yy : 0) - 1900;
    if (pm >= 0) {
        tm->tm_hour %= 12;
        if (pm)
            tm->tm_hour += 12;
    }
    return (char *) s;
}
