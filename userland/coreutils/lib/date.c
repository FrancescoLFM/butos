/* Date parsing for date -d, touch -d/-t and date's set operand (UTC only) */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cu.h"

/* Reads exactly n digits */
static int digits(const char **p, int n, int *out)
{
    int v = 0;

    for (int i = 0; i < n; i++) {
        if (!isdigit((unsigned char) (*p)[i]))
            return -1;
        v = v * 10 + ((*p)[i] - '0');
    }
    *p += n;
    *out = v;
    return 0;
}

static int valid_tm(const struct tm *tm)
{
    return tm->tm_mon >= 0 && tm->tm_mon < 12 && tm->tm_mday >= 1 && tm->tm_mday <= 31 &&
           tm->tm_hour >= 0 && tm->tm_hour < 24 && tm->tm_min >= 0 && tm->tm_min < 60 &&
           tm->tm_sec >= 0 && tm->tm_sec <= 60;
}

static int finish(struct tm *tm, time_t *out)
{
    if (!valid_tm(tm))
        return -1;
    *out = timegm(tm);
    return 0;
}

/* HH:MM[:SS] */
static int clock_part(const char **p, struct tm *tm)
{
    if (digits(p, 2, &tm->tm_hour) < 0 || **p != ':')
        return -1;
    (*p)++;
    if (digits(p, 2, &tm->tm_min) < 0)
        return -1;
    tm->tm_sec = 0;
    if (**p == ':') {
        (*p)++;
        if (digits(p, 2, &tm->tm_sec) < 0)
            return -1;
        if (**p == '.')         /* fractional seconds are ignored */
            for ((*p)++; isdigit((unsigned char) **p); (*p)++)
                ;
    }
    return 0;
}

static int zone_suffix(const char *p)
{
    while (*p == ' ')
        p++;
    return *p == '\0' || strcmp(p, "UTC") == 0 || strcmp(p, "GMT") == 0 ||
           strcmp(p, "Z") == 0 || strcmp(p, "+0000") == 0 || strcmp(p, "+00:00") == 0;
}

int cu_parse_date(const char *s, time_t *out)
{
    time_t now = time(NULL);
    struct tm tm;
    const char *p = s;
    char *end;

    while (*p == ' ')
        p++;
    if (*p == '@') {
        long long v = strtoll(p + 1, &end, 10);
        if (end == p + 1)
            return -1;
        if (*end == '.')
            for (end++; isdigit((unsigned char) *end); end++)
                ;
        if (!zone_suffix(end))
            return -1;
        *out = (time_t) v;
        return 0;
    }
    if (strcmp(p, "now") == 0 || strcmp(p, "today") == 0) {
        *out = now;
        return 0;
    }
    if (strcmp(p, "yesterday") == 0) {
        *out = now - 86400;
        return 0;
    }
    if (strcmp(p, "tomorrow") == 0) {
        *out = now + 86400;
        return 0;
    }

    gmtime_r(&now, &tm);
    if (isdigit((unsigned char) p[0]) && isdigit((unsigned char) p[1]) && p[2] == ':') {
        if (clock_part(&p, &tm) < 0 || !zone_suffix(p))
            return -1;
        return finish(&tm, out);
    }
    if (digits(&p, 4, &tm.tm_year) < 0 || *p++ != '-')
        return -1;
    tm.tm_year -= 1900;
    if (digits(&p, 2, &tm.tm_mon) < 0 || *p++ != '-')
        return -1;
    tm.tm_mon--;
    if (digits(&p, 2, &tm.tm_mday) < 0)
        return -1;
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    if (*p == ' ' || *p == 'T') {
        const char *q = p + 1;
        if (isdigit((unsigned char) *q)) {
            if (clock_part(&q, &tm) < 0)
                return -1;
            p = q;
        }
    }
    if (!zone_suffix(p))
        return -1;
    return finish(&tm, out);
}

static int year_of(int yy)
{
    return yy < 69 ? 2000 + yy : 1900 + yy;
}

int cu_parse_stamp(const char *s, time_t *out)
{
    time_t now = time(NULL);
    struct tm tm;
    const char *dot = strchr(s, '.');
    size_t n = dot ? (size_t) (dot - s) : strlen(s);
    const char *p = s;
    int v;

    gmtime_r(&now, &tm);
    tm.tm_sec = 0;
    if (n == 12) {
        if (digits(&p, 4, &v) < 0)
            return -1;
        tm.tm_year = v - 1900;
    } else if (n == 10) {
        if (digits(&p, 2, &v) < 0)
            return -1;
        tm.tm_year = year_of(v) - 1900;
    } else if (n != 8) {
        return -1;
    }
    if (digits(&p, 2, &tm.tm_mon) < 0 || digits(&p, 2, &tm.tm_mday) < 0 ||
        digits(&p, 2, &tm.tm_hour) < 0 || digits(&p, 2, &tm.tm_min) < 0)
        return -1;
    tm.tm_mon--;
    if (dot) {
        p = dot + 1;
        if (digits(&p, 2, &tm.tm_sec) < 0 || *p != '\0')
            return -1;
    }
    return finish(&tm, out);
}

int cu_parse_date_operand(const char *s, time_t *out)
{
    time_t now = time(NULL);
    struct tm tm;
    size_t n = strlen(s);
    const char *p = s;
    int v;

    gmtime_r(&now, &tm);
    tm.tm_sec = 0;
    if (n != 8 && n != 10 && n != 12)
        return -1;
    if (digits(&p, 2, &tm.tm_mon) < 0 || digits(&p, 2, &tm.tm_mday) < 0 ||
        digits(&p, 2, &tm.tm_hour) < 0 || digits(&p, 2, &tm.tm_min) < 0)
        return -1;
    tm.tm_mon--;
    if (n == 10) {
        if (digits(&p, 2, &v) < 0)
            return -1;
        tm.tm_year = year_of(v) - 1900;
    } else if (n == 12) {
        if (digits(&p, 4, &v) < 0)
            return -1;
        tm.tm_year = v - 1900;
    }
    return finish(&tm, out);
}
