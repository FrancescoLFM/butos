/* Numbers: human readable sizes, size and integer operands */

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <strings.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

char *cu_human(long long n, char *buf)
{
    static const char units[] = "KMGTPE";
    long long scaled;
    int u = -1;

    if (n < 1024) {
        sprintf(buf, "%lld", n);
        return buf;
    }
    /* Value in tenths of the unit, rounded up like GNU ls -h */
    for (;;) {
        long long div = 1024;
        u++;
        for (int i = 0; i < u; i++)
            div *= 1024;
        scaled = (n * 10 + div - 1) / div;      /* tenths, ceiling */
        if (scaled < 100) {
            sprintf(buf, "%lld.%lld%c", scaled / 10, scaled % 10, units[u]);
            return buf;
        }
        scaled = (n + div - 1) / div;           /* whole units, ceiling */
        if (scaled < 1024 || units[u + 1] == '\0') {
            sprintf(buf, "%lld%c", scaled, units[u]);
            return buf;
        }
    }
}

int cu_parse_size(const char *s, long long *out)
{
    static const struct { const char *suf; long long mul; } sufs[] = {
        { "", 1 }, { "b", 512 }, { "c", 1 }, { "w", 2 },
        { "K", 1024 }, { "k", 1024 }, { "KiB", 1024 }, { "kB", 1000 }, { "KB", 1000 },
        { "M", 1024 * 1024 }, { "MiB", 1024 * 1024 }, { "MB", 1000 * 1000 },
        { "G", 1024 * 1024 * 1024 }, { "GiB", 1024 * 1024 * 1024 }, { "GB", 1000 * 1000 * 1000 },
    };
    char *end;
    long long v;

    if (*s < '0' || *s > '9')
        return -1;
    errno = 0;
    v = strtoll(s, &end, 10);
    if (errno)
        return -1;
    for (size_t i = 0; i < sizeof sufs / sizeof sufs[0]; i++) {
        if (strcmp(end, sufs[i].suf) == 0) {
            if (v > LLONG_MAX / sufs[i].mul)
                return -1;
            *out = v * sufs[i].mul;
            return 0;
        }
    }
    return -1;
}

int cu_parse_long(const char *s, long *out)
{
    char *end;
    long v;

    if (*s == '\0')
        return -1;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno || *end != '\0')
        return -1;
    *out = v;
    return 0;
}

static const struct { const char *name; int num; } signals[] = {
    { "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "ILL", SIGILL },
    { "TRAP", SIGTRAP }, { "ABRT", SIGABRT }, { "IOT", SIGABRT }, { "BUS", SIGBUS },
    { "FPE", SIGFPE }, { "KILL", SIGKILL }, { "USR1", SIGUSR1 }, { "SEGV", SIGSEGV },
    { "USR2", SIGUSR2 }, { "PIPE", SIGPIPE }, { "ALRM", SIGALRM }, { "TERM", SIGTERM },
    { "STKFLT", SIGSTKFLT }, { "CHLD", SIGCHLD }, { "CONT", SIGCONT }, { "STOP", SIGSTOP },
    { "TSTP", SIGTSTP }, { "TTIN", SIGTTIN }, { "TTOU", SIGTTOU }, { "URG", SIGURG },
    { "XCPU", SIGXCPU }, { "XFSZ", SIGXFSZ }, { "VTALRM", SIGVTALRM }, { "PROF", SIGPROF },
    { "WINCH", SIGWINCH }, { "IO", SIGIO }, { "PWR", SIGPWR }, { "SYS", SIGSYS },
};

int cu_parse_signal(const char *s)
{
    long n;

    if (isdigit((unsigned char) *s))
        return cu_parse_long(s, &n) == 0 && n >= 0 && n < 32 ? (int) n : -1;
    if (strncasecmp(s, "SIG", 3) == 0)
        s += 3;
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++)
        if (strcasecmp(s, signals[i].name) == 0)
            return signals[i].num;
    return -1;
}

int cu_parse_duration(const char *s, double *out)
{
    char *end;
    double v;

    if (*s == '\0' || *s == '-' || isspace((unsigned char) *s))
        return -1;
    errno = 0;
    v = strtod(s, &end);
    if (end == s || errno)
        return -1;
    if (*end == 'm')
        v *= 60;
    else if (*end == 'h')
        v *= 3600;
    else if (*end == 'd')
        v *= 86400;
    else if (*end != 's' && *end != '\0')
        return -1;
    if (*end != '\0' && end[1] != '\0')
        return -1;
    if (v != v || v < 0)
        return -1;
    *out = v;
    return 0;
}
