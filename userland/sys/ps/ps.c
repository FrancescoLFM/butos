/*
 * ps - report process status
 *
 *   ps [-AefjlN] [-o format] [-p pidlist] [-t ttylist]   (POSIX)
 *   ps aux / ps ax / ps j                                 (BSD style)
 *
 * Reads /proc/<pid>/stat (Linux format), /proc/<pid>/cmdline and the user
 * (when stat is missing, everything) in /proc/<pid>/status.
 */
#include <ctype.h>
#include <dirent.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>

#include "sysutil.h"

#ifndef HZ
#define HZ 100
#endif

struct proc {
    int pid, ppid, pgid, sid, tpgid;
    unsigned uid;               /* effective */
    unsigned tty;
    char state;
    char comm[64];
    char *args;
    unsigned long utime, stime, start;
    unsigned long vsz, rss;     /* bytes, pages */
};

enum col {
    C_PID, C_PPID, C_PGID, C_SID, C_STAT, C_S, C_TTY, C_TIME, C_CMD, C_ARGS, C_UID, C_USER,
    C_STIME, C_ETIME, C_VSZ, C_RSS, C_PRI, C_NI, C_C, C_F, C_ADDR, C_SZ, C_WCHAN, C_PCPU, C_PMEM,
    C_TPGID,
};

static const struct {
    const char *name;
    const char *header;
    int width;                  /* negative: left aligned */
    enum col col;
} keywords[] = {
    {"pid", "PID", 5, C_PID}, {"ppid", "PPID", 5, C_PPID}, {"pgid", "PGID", 5, C_PGID},
    {"pgrp", "PGID", 5, C_PGID}, {"sid", "SID", 5, C_SID}, {"sess", "SID", 5, C_SID},
    {"stat", "STAT", -4, C_STAT}, {"state", "S", 1, C_S}, {"s", "S", 1, C_S},
    {"tty", "TT", -8, C_TTY}, {"tt", "TT", -8, C_TTY},
    {"tname", "TTY", -8, C_TTY}, {"uid_hack", "UID", -8, C_USER}, {"time", "TIME", 8, C_TIME},
    {"cputime", "TIME", 8, C_TIME}, {"comm", "COMMAND", -16, C_CMD}, {"ucomm", "COMMAND", -16, C_CMD},
    {"args", "COMMAND", -27, C_ARGS}, {"cmd", "CMD", -27, C_ARGS}, {"command", "COMMAND", -27, C_ARGS},
    {"uid", "UID", 5, C_UID}, {"user", "USER", -8, C_USER}, {"ruser", "RUSER", -8, C_USER},
    {"stime", "STIME", 5, C_STIME}, {"start", "STIME", 5, C_STIME}, {"etime", "ELAPSED", 11, C_ETIME},
    {"vsz", "VSZ", 6, C_VSZ}, {"vsize", "VSZ", 6, C_VSZ}, {"rss", "RSS", 5, C_RSS},
    {"rssize", "RSS", 5, C_RSS}, {"pri", "PRI", 3, C_PRI}, {"nice", "NI", 3, C_NI},
    {"ni", "NI", 3, C_NI}, {"c", "C", 2, C_C}, {"f", "F", 1, C_F}, {"addr", "ADDR", 4, C_ADDR},
    {"sz", "SZ", 5, C_SZ}, {"wchan", "WCHAN", -6, C_WCHAN}, {"pcpu", "%CPU", 4, C_PCPU},
    {"%cpu", "%CPU", 4, C_PCPU}, {"pmem", "%MEM", 4, C_PMEM}, {"%mem", "%MEM", 4, C_PMEM},
    {"tpgid", "TPGID", 5, C_TPGID},
};

#define NKEYWORDS (sizeof(keywords) / sizeof(keywords[0]))
#define MAXCOLS 32

struct column {
    enum col col;
    const char *header;
    int width;
};

static struct column cols[MAXCOLS];
static int ncols;
static unsigned long uptime_ticks;
static time_t boot_time;
static unsigned long mem_total_kb;

static void usage(void)
{
    fprintf(stderr,
        "Usage: ps [-AefjlN] [-o format] [-p pids] [-t ttys]\n"
        "       ps [aux]\n"
        "  -A, -e   every process          -f   full format\n"
        "  -l       long format            -j   jobs format (PGID, SID)\n"
        "  -o fmt   columns: pid,ppid,pgid,sid,stat,tty,time,etime,vsz,rss,comm,args,...\n"
        "  -p list  only these pids        -t list  only these terminals\n"
        "  -N       negate the selection   --no-headers  no header line\n");
    exit(2);
}

static int add_column(const char *spec)
{
    char name[32];
    const char *eq = strchr(spec, '=');
    size_t n = eq ? (size_t) (eq - spec) : strlen(spec);

    if (n >= sizeof(name) || ncols >= MAXCOLS)
        return -1;
    for (size_t i = 0; i < n; i++)
        name[i] = (char) tolower((unsigned char) spec[i]);
    name[n] = '\0';
    for (size_t i = 0; i < NKEYWORDS; i++)
        if (strcmp(keywords[i].name, name) == 0) {
            cols[ncols].col = keywords[i].col;
            cols[ncols].width = keywords[i].width;
            cols[ncols].header = eq ? strdup(eq + 1) : keywords[i].header;
            if (eq) {
                int w = (int) strlen(eq + 1);

                if (w > abs(cols[ncols].width))
                    cols[ncols].width = cols[ncols].width < 0 ? -w : w;
            }
            ncols++;
            return 0;
        }
    return -1;
}

static void add_format(const char *fmt)
{
    char *copy = strdup(fmt), *tok, *save = NULL;

    /* "-o args=CMD" style headers may contain commas only as the last item */
    for (tok = strtok_r(copy, ", \t", &save); tok != NULL; tok = strtok_r(NULL, ", \t", &save))
        if (add_column(tok) < 0) {
            fprintf(stderr, "ps: unknown format keyword '%s'\n", tok);
            exit(2);
        }
    free(copy);
}

static void tty_name(unsigned tty, char *buf, size_t n)
{
    unsigned major = (tty >> 8) & 0xFFF, minor = (tty & 0xFF) | ((tty >> 12) & 0xFFF00);

    if (tty == 0)
        snprintf(buf, n, "?");
    else if (major == 5 && minor == 1)
        snprintf(buf, n, "console");
    else if (major == 4 && minor >= 64)
        snprintf(buf, n, "ttyS%u", minor - 64);
    else if (major == 4)
        snprintf(buf, n, "tty%u", minor);
    else if (major == 136)
        snprintf(buf, n, "pts/%u", minor);
    else
        snprintf(buf, n, "%u,%u", major, minor);
}

/* Parses /proc/<pid>/stat; the command name may contain spaces and ')' */
static int read_stat(const char *dir, struct proc *p)
{
    char path[64], *text, *close, *s;
    unsigned long f[24];
    int n = 0;

    snprintf(path, sizeof(path), "/proc/%s/stat", dir);
    text = read_file(path, NULL);
    if (text == NULL)
        return -1;
    close = strrchr(text, ')');
    s = strchr(text, '(');
    if (close == NULL || s == NULL) {
        free(text);
        return -1;
    }
    p->pid = atoi(text);
    snprintf(p->comm, sizeof(p->comm), "%.*s", (int) (close - s - 1), s + 1);
    s = close + 1;
    while (*s == ' ')
        s++;
    p->state = *s ? *s++ : '?';
    memset(f, 0, sizeof(f));
    /* fields 4.. : ppid pgrp session tty_nr tpgid flags minflt cminflt majflt cmajflt
       utime stime cutime cstime priority nice threads itreal starttime vsize rss */
    while (*s && n < 24) {
        char *end;
        long v = strtol(s, &end, 10);

        if (end == s)
            break;
        f[n++] = (unsigned long) v;
        s = end;
    }
    free(text);
    p->ppid = (int) f[0];
    p->pgid = (int) f[1];
    p->sid = (int) f[2];
    p->tty = (unsigned) f[3];
    p->tpgid = (int) f[4];
    p->utime = f[10];
    p->stime = f[11];
    p->start = f[18];
    p->vsz = f[19];
    p->rss = f[20];
    return 0;
}

/* Fallback: /proc/<pid>/status (Name, State, Pid, PPid, Pgid, Sid, VmRSS, Utime, Stime) */
static int read_status(const char *dir, struct proc *p)
{
    char path[64], val[64], *text;

    snprintf(path, sizeof(path), "/proc/%s/status", dir);
    text = read_file(path, NULL);
    if (text == NULL)
        return -1;
    memset(p, 0, sizeof(*p));
    p->pid = atoi(dir);
    if (proc_key(text, "Name", val, sizeof(val)) == 0)
        snprintf(p->comm, sizeof(p->comm), "%s", val);
    p->state = proc_key(text, "State", val, sizeof(val)) == 0 ? val[0] : '?';
    if (proc_key(text, "PPid", val, sizeof(val)) == 0)
        p->ppid = atoi(val);
    if (proc_key(text, "Pgid", val, sizeof(val)) == 0)
        p->pgid = atoi(val);
    if (proc_key(text, "Sid", val, sizeof(val)) == 0)
        p->sid = atoi(val);
    if (proc_key(text, "VmRSS", val, sizeof(val)) == 0)
        p->rss = strtoul(val, NULL, 10) / 4;
    if (proc_key(text, "Utime", val, sizeof(val)) == 0)
        p->utime = strtoul(val, NULL, 10);
    if (proc_key(text, "Stime", val, sizeof(val)) == 0)
        p->stime = strtoul(val, NULL, 10);
    free(text);
    return 0;
}

static void read_owner(const char *dir, struct proc *p)
{
    char path[64], val[64], *text;
    unsigned real, eff;

    snprintf(path, sizeof(path), "/proc/%s/status", dir);
    text = read_file(path, NULL);
    p->uid = 0;
    if (text != NULL && proc_key(text, "Uid", val, sizeof(val)) == 0 && sscanf(val, "%u %u", &real, &eff) == 2)
        p->uid = eff;
    free(text);
}

static void user_name(unsigned uid, char *buf, size_t n)
{
    static unsigned last = (unsigned) -1;
    static char name[33];

    if (uid != last) {
        struct passwd *pw = getpwuid(uid);

        last = uid;
        if (pw != NULL)
            snprintf(name, sizeof(name), "%s", pw->pw_name);
        else
            snprintf(name, sizeof(name), "%u", uid);
    }
    snprintf(buf, n, "%s", name);
}

static void read_cmdline(const char *dir, struct proc *p)
{
    char path[64];
    size_t len = 0;
    char *text;

    snprintf(path, sizeof(path), "/proc/%s/cmdline", dir);
    text = read_file(path, &len);
    if (text == NULL || len == 0) {
        free(text);
        p->args = malloc(strlen(p->comm) + 3);
        if (p->args != NULL)
            sprintf(p->args, "[%s]", p->comm);
        return;
    }
    while (len > 0 && text[len - 1] == '\0')
        len--;
    for (size_t i = 0; i < len; i++)
        if (text[i] == '\0' || text[i] == '\n')
            text[i] = ' ';
    text[len] = '\0';
    p->args = text;
}

static void fmt_time(unsigned long ticks, char *buf, size_t n)
{
    unsigned long s = ticks / HZ;

    if (s >= 86400)
        snprintf(buf, n, "%lu-%02lu:%02lu:%02lu", s / 86400, s / 3600 % 24, s / 60 % 60, s % 60);
    else
        snprintf(buf, n, "%02lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
}

static void fmt_etime(unsigned long ticks, char *buf, size_t n)
{
    unsigned long s = ticks / HZ;

    if (s >= 86400)
        snprintf(buf, n, "%lu-%02lu:%02lu:%02lu", s / 86400, s / 3600 % 24, s / 60 % 60, s % 60);
    else if (s >= 3600)
        snprintf(buf, n, "%02lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(buf, n, "%02lu:%02lu", s / 60, s % 60);
}

static void bsd_stat(const struct proc *p, char *buf, size_t n)
{
    size_t k = 0;

    buf[k++] = p->state;
    if (p->sid == p->pid && k + 1 < n)
        buf[k++] = 's';
    if (p->tty != 0 && p->tpgid == p->pgid && k + 1 < n)
        buf[k++] = '+';
    buf[k] = '\0';
}

static void cell(const struct column *c, const struct proc *p, char *buf, size_t n)
{
    unsigned long elapsed = uptime_ticks > p->start ? uptime_ticks - p->start : 0;

    switch (c->col) {
    case C_PID: snprintf(buf, n, "%d", p->pid); break;
    case C_PPID: snprintf(buf, n, "%d", p->ppid); break;
    case C_PGID: snprintf(buf, n, "%d", p->pgid); break;
    case C_SID: snprintf(buf, n, "%d", p->sid); break;
    case C_TPGID: snprintf(buf, n, "%d", p->tpgid); break;
    case C_STAT: bsd_stat(p, buf, n); break;
    case C_S: snprintf(buf, n, "%c", p->state); break;
    case C_TTY: tty_name(p->tty, buf, n); break;
    case C_TIME: fmt_time(p->utime + p->stime, buf, n); break;
    case C_ETIME: fmt_etime(elapsed, buf, n); break;
    case C_CMD: snprintf(buf, n, "%s", p->comm); break;
    case C_ARGS: snprintf(buf, n, "%s", p->args ? p->args : p->comm); break;
    case C_UID: snprintf(buf, n, "%u", p->uid); break;
    case C_USER: user_name(p->uid, buf, n); break;
    case C_STIME: {
        time_t t = boot_time + (time_t) (p->start / HZ);
        struct tm tm;

        gmtime_r(&t, &tm);
        snprintf(buf, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
        break;
    }
    case C_VSZ: snprintf(buf, n, "%lu", p->vsz / 1024); break;
    case C_RSS: snprintf(buf, n, "%lu", p->rss * 4); break;
    case C_SZ: snprintf(buf, n, "%lu", p->vsz / 4096); break;
    case C_PRI: snprintf(buf, n, "80"); break;
    case C_NI: snprintf(buf, n, "0"); break;
    case C_C: snprintf(buf, n, "%lu", elapsed ? (p->utime + p->stime) * 100 / elapsed : 0); break;
    case C_PCPU: {
        unsigned long pc = elapsed ? (p->utime + p->stime) * 1000 / elapsed : 0;

        snprintf(buf, n, "%lu.%lu", pc / 10, pc % 10);
        break;
    }
    case C_PMEM: {
        unsigned long pm = mem_total_kb ? p->rss * 4 * 1000 / mem_total_kb : 0;

        snprintf(buf, n, "%lu.%lu", pm / 10, pm % 10);
        break;
    }
    case C_F: snprintf(buf, n, "0"); break;
    case C_ADDR: snprintf(buf, n, "-"); break;
    case C_WCHAN: snprintf(buf, n, "%s", p->state == 'S' ? "wait" : "-"); break;
    }
}

static void print_row(const struct proc *p)
{
    char buf[4096];

    for (int i = 0; i < ncols; i++) {
        const struct column *c = &cols[i];
        int last = i == ncols - 1;

        if (p == NULL)
            snprintf(buf, sizeof(buf), "%s", c->header);
        else
            cell(c, p, buf, sizeof(buf));
        if (i > 0)
            putchar(' ');
        if (last && c->width < 0)
            fputs(buf, stdout);
        else
            printf("%*s", c->width, buf);
    }
    putchar('\n');
}

static int in_list(const char *list, const char *item)
{
    char *copy, *tok, *save = NULL;
    int found = 0;

    if (list == NULL)
        return 0;
    copy = strdup(list);
    for (tok = strtok_r(copy, ", \t", &save); tok && !found; tok = strtok_r(NULL, ", \t", &save))
        found = strcmp(tok, item) == 0;
    free(copy);
    return found;
}

static int cmp_pid(const void *a, const void *b)
{
    return ((const struct proc *) a)->pid - ((const struct proc *) b)->pid;
}

int main(int argc, char **argv)
{
    int all = 0, full = 0, longf = 0, jobs = 0, negate = 0, headers = 1, bsd_x = 0, bsd_a = 0, bsd_u = 0;
    const char *pids = NULL, *ttys = NULL;
    struct proc self, *procs = NULL;
    int nprocs = 0, cap = 0;
    DIR *d;
    struct dirent *de;
    char *text;
    char self_dir[16];

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--no-headers") == 0 || strcmp(a, "--no-heading") == 0) {
            headers = 0;
            continue;
        }
        if (strcmp(a, "--help") == 0)
            usage();
        if (a[0] != '-') {
            /* BSD options: aux */
            for (const char *p = a; *p; p++)
                switch (*p) {
                case 'a': bsd_a = 1; break;
                case 'x': bsd_x = 1; break;
                case 'u': bsd_u = 1; break;
                case 'j': jobs = 1; break;
                case 'l': longf = 1; break;
                case 'w': break;
                default: usage();
                }
            continue;
        }
        for (const char *p = a + 1; *p; p++) {
            switch (*p) {
            case 'A': case 'e': all = 1; break;
            case 'a': all = 1; break;
            case 'd': all = 1; break;
            case 'f': full = 1; break;
            case 'l': longf = 1; break;
            case 'j': jobs = 1; break;
            case 'N': negate = 1; break;
            case 'w': break;
            case 'o': case 'p': case 't': case 'u': case 'U': case 'g': case 'G': {
                const char *arg = p[1] ? p + 1 : (i + 1 < argc ? argv[++i] : NULL);

                if (arg == NULL)
                    usage();
                if (*p == 'o')
                    add_format(arg);
                else if (*p == 'p')
                    pids = arg;
                else if (*p == 't')
                    ttys = arg;
                p += strlen(p) - 1;
                break;
            }
            default:
                usage();
            }
        }
    }

    if ((text = read_file("/proc/uptime", NULL)) != NULL) {
        double up = strtod(text, NULL);

        uptime_ticks = (unsigned long) (up * HZ);
        boot_time = time(NULL) - (time_t) up;
        free(text);
    } else {
        struct timespec ts;

        clock_gettime(CLOCK_MONOTONIC, &ts);
        uptime_ticks = (unsigned long) ts.tv_sec * HZ + (unsigned long) ts.tv_nsec / (1000000000 / HZ);
        boot_time = time(NULL) - ts.tv_sec;
    }
    if ((text = read_file("/proc/meminfo", NULL)) != NULL) {
        long long kb = proc_kb(text, "MemTotal");

        mem_total_kb = kb > 0 ? (unsigned long) kb : 0;
        free(text);
    }

    if (ncols == 0) {
        if (bsd_u)
            add_format("user,pid,%cpu,%mem,vsz,rss,tname,stat,start,time,command");
        else if (jobs && !full && !longf)
            add_format("pid,pgid,sid,tname,time,cmd");
        else if (full)
            add_format(longf ? "f,s,uid,pid,ppid,c,pri,ni,addr,sz,wchan,stime,tname,time,args"
                             : "uid_hack,pid,ppid,c,stime,tname,time,args");
        else if (longf)
            add_format("f,s,uid,pid,ppid,c,pri,ni,addr,sz,wchan,tname,time,comm");
        else if (bsd_a || bsd_x)
            add_format("pid,tname,stat,time,command");
        else
            add_format("pid,tname,time,comm");
        if (full && cols[ncols - 1].col == C_ARGS)
            cols[ncols - 1].header = "CMD";
        if (!full && !bsd_u && !bsd_a && !bsd_x && cols[ncols - 1].col == C_CMD)
            cols[ncols - 1].header = "CMD";
    }

    memset(&self, 0, sizeof(self));
    snprintf(self_dir, sizeof(self_dir), "%d", (int) getpid());
    if (read_stat(self_dir, &self) < 0)
        read_status(self_dir, &self);

    d = opendir("/proc");
    if (d == NULL) {
        perror("ps: /proc");
        return 1;
    }
    while ((de = readdir(d)) != NULL) {
        struct proc p;
        int sel;

        if (!isdigit((unsigned char) de->d_name[0]))
            continue;
        memset(&p, 0, sizeof(p));
        if (read_stat(de->d_name, &p) < 0 && read_status(de->d_name, &p) < 0)
            continue;
        if (pids != NULL || ttys != NULL) {
            char tn[32];

            tty_name(p.tty, tn, sizeof(tn));
            sel = (pids && in_list(pids, de->d_name)) || (ttys && in_list(ttys, tn));
        } else if (all || (bsd_a && bsd_x)) {
            sel = 1;
        } else if (bsd_a) {
            sel = p.tty != 0;
        } else if (bsd_x) {
            sel = 1;
        } else {
            sel = p.tty == self.tty;
        }
        if (negate)
            sel = !sel;
        if (!sel)
            continue;
        read_owner(de->d_name, &p);
        read_cmdline(de->d_name, &p);
        if (nprocs == cap) {
            cap = cap ? cap * 2 : 32;
            procs = realloc(procs, sizeof(*procs) * (size_t) cap);
            if (procs == NULL) {
                perror("ps");
                return 1;
            }
        }
        procs[nprocs++] = p;
    }
    closedir(d);
    qsort(procs, (size_t) nprocs, sizeof(*procs), cmp_pid);
    if (headers)
        print_row(NULL);
    for (int i = 0; i < nprocs; i++)
        print_row(&procs[i]);
    return pids != NULL && nprocs == 0 ? 1 : 0;
}
