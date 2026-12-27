/* Password hashes: /etc/shadow, which only root reads */

#include <shadow.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../internal/userdb.h"

static long number(const char *s)
{
    return *s ? strtol(s, NULL, 10) : -1;
}

static int parse_sp(char *line, struct spwd *sp)
{
    char *f[9];
    int n = __userdb_split(line, f, 9), i;

    if (n < 2 || !*f[0] || *f[0] == '#')
        return 0;
    for (i = n; i < 9; i++)
        f[i] = "";
    sp->sp_namp = f[0];
    sp->sp_pwdp = f[1];
    sp->sp_lstchg = number(f[2]);
    sp->sp_min = number(f[3]);
    sp->sp_max = number(f[4]);
    sp->sp_warn = number(f[5]);
    sp->sp_inact = number(f[6]);
    sp->sp_expire = number(f[7]);
    sp->sp_flag = (unsigned long) number(f[8]);
    return 1;
}

static FILE *sp_file;

void setspent(void)
{
    if (sp_file)
        rewind(sp_file);
}

void endspent(void)
{
    if (sp_file)
        fclose(sp_file);
    sp_file = NULL;
}

struct spwd *fgetspent(FILE *f)
{
    static char line[512];
    static struct spwd sp;

    while (__userdb_line(f, line, sizeof line))
        if (parse_sp(line, &sp))
            return &sp;
    return NULL;
}

struct spwd *sgetspent(const char *s)
{
    static char line[512];
    static struct spwd sp;

    if (strlen(s) >= sizeof line)
        return NULL;
    strcpy(line, s);
    line[strcspn(line, "\n")] = 0;
    return parse_sp(line, &sp) ? &sp : NULL;
}

struct spwd *getspent(void)
{
    if (!sp_file && !(sp_file = fopen(SHADOW, "re")))
        return NULL;
    return fgetspent(sp_file);
}

int getspnam_r(const char *name, struct spwd *sp, char *buf, size_t size, struct spwd **res)
{
    FILE *f = fopen(SHADOW, "re");

    *res = NULL;
    if (!f)
        return errno;
    while (__userdb_line(f, buf, size))
        if (parse_sp(buf, sp) && !strcmp(sp->sp_namp, name)) {
            *res = sp;
            break;
        }
    fclose(f);
    return 0;
}

struct spwd *getspnam(const char *name)
{
    static char buf[512];
    static struct spwd sp;
    struct spwd *res;
    int e = getspnam_r(name, &sp, buf, sizeof buf, &res);

    if (e)
        errno = e;
    return res;
}

static void put_number(FILE *f, long v)
{
    if (v != -1)
        fprintf(f, "%ld", v);
}

int putspent(const struct spwd *sp, FILE *f)
{
    long v[7] = { sp->sp_lstchg, sp->sp_min, sp->sp_max, sp->sp_warn, sp->sp_inact, sp->sp_expire,
                  (long) sp->sp_flag };
    int i;

    fprintf(f, "%s:%s", sp->sp_namp, sp->sp_pwdp);
    for (i = 0; i < 7; i++) {
        putc(':', f);
        put_number(f, v[i]);
    }
    putc('\n', f);
    return ferror(f) ? -1 : 0;
}

/* ---- lock ---- */

/* On a filesystem that doesn't survive a reboot */
#define LOCK "/run/passwd.lock"

static int locked;

/* The lock of a process that died doesn't count */
static int stale(void)
{
    char buf[16];
    int fd = open(LOCK, O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0)
        return errno == ENOENT;
    n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return 0;                   /* being written */
    buf[n] = 0;
    return kill(atoi(buf), 0) < 0 && errno == ESRCH;
}

int lckpwdf(void)
{
    char buf[16];
    int tries, fd, n;

    if (locked) {
        errno = EDEADLK;
        return -1;
    }
    for (tries = 0; tries < 150; tries++) {
        fd = open(LOCK, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0) {
            n = snprintf(buf, sizeof buf, "%d", (int) getpid());
            if (write(fd, buf, (size_t) n) != n) {
                close(fd);
                unlink(LOCK);
                return -1;
            }
            close(fd);
            locked = 1;
            return 0;
        }
        if (errno != EEXIST)
            return -1;
        if (stale())
            unlink(LOCK);
        else
            usleep(100000);
    }
    errno = EAGAIN;
    return -1;
}

int ulckpwdf(void)
{
    if (!locked) {
        errno = EINVAL;
        return -1;
    }
    locked = 0;
    return unlink(LOCK);
}
