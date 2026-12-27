#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

#define LOG_FILE "/var/log/auth.log"

extern char **environ;

void auth_become(const struct passwd *pw)
{
    if (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 || setuid(pw->pw_uid) < 0)
        err(1, "can't become %s", pw->pw_name);
    if (pw->pw_uid && (setuid(0) == 0 || seteuid(0) == 0))
        errx(1, "root privileges could not be dropped");
}

static char *copy(const char *s)
{
    char *r = strdup(s);

    if (!r)
        err(1, NULL);
    return r;
}

struct passwd *auth_copy_pw(const struct passwd *pw)
{
    struct passwd *c = malloc(sizeof *c);

    if (!c)
        err(1, NULL);
    c->pw_name = copy(pw->pw_name);
    c->pw_passwd = copy(pw->pw_passwd);
    c->pw_uid = pw->pw_uid;
    c->pw_gid = pw->pw_gid;
    c->pw_gecos = copy(pw->pw_gecos);
    c->pw_dir = copy(pw->pw_dir);
    c->pw_shell = copy(pw->pw_shell);
    return c;
}

struct passwd *auth_whoami(void)
{
    struct passwd *pw = getpwuid(getuid());

    if (!pw)
        errx(1, "you (uid %u) are not in /etc/passwd", (unsigned) getuid());
    return auth_copy_pw(pw);
}

void auth_new_env(const struct passwd *pw)
{
    static const char *const keep[] = { "TERM", "LANG", "LC_ALL", "LC_CTYPE", "TZ" };
    char *vals[5];
    int i;

    for (i = 0; i < 5; i++) {
        const char *v = getenv(keep[i]);

        /* Names, not paths of files to read with somebody else's rights */
        vals[i] = v && !strchr(v, '/') && !strchr(v, '%') && strlen(v) < 64 ? copy(v) : NULL;
    }
    if (clearenv() < 0)
        err(1, NULL);
    for (i = 0; i < 5; i++)
        if (vals[i])
            setenv(keep[i], vals[i], 1);
    if (!getenv("TERM"))
        setenv("TERM", "vt100", 1);
    setenv("PATH", PATH_LOGIN, 1);
    setenv("HOME", pw->pw_dir, 1);
    setenv("SHELL", pw->pw_shell, 1);
    setenv("USER", pw->pw_name, 1);
    if (setenv("LOGNAME", pw->pw_name, 1) < 0)
        err(1, NULL);
}

void auth_exec_shell(const char *shell, int login, char *const args[])
{
    const char *base = strrchr(shell, '/');
    char argv0[64], **argv;
    int n = 0, i;

    while (args && args[n])
        n++;
    argv = calloc((size_t) n + 2, sizeof *argv);
    if (!argv)
        err(1, NULL);
    snprintf(argv0, sizeof argv0, "%s%s", login ? "-" : "", base ? base + 1 : shell);
    argv[0] = argv0;
    for (i = 0; i < n; i++)
        argv[i + 1] = args[i];
    execv(shell, argv);
    err(errno == ENOENT ? 127 : 126, "%s", shell);
}

const char *auth_tty(void)
{
    const char *t = NULL;
    int fd;

    for (fd = 0; fd < 3 && !t; fd++)
        t = ttyname(fd);
    return t ? t : "?";
}

void auth_log(const char *fmt, ...)
{
    char msg[512], when[32], *p;
    time_t now = time(NULL);
    struct tm tm;
    va_list ap;
    int fd, n;
    mode_t mask;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    /* User names and commands must not fake other lines */
    for (p = msg; *p; p++)
        if ((unsigned char) *p < ' ' || *p == 0x7f)
            *p = '?';
    localtime_r(&now, &tm);
    strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);

    mkdir("/var/log", 0755);
    mask = umask(077);
    fd = open(LOG_FILE, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    umask(mask);
    if (fd < 0)
        return;
    {
        char line[640];

        n = snprintf(line, sizeof line, "%s %s[%d]: %s\n", when, program_invocation_short_name, (int) getpid(), msg);
        (void) !write(fd, line, (size_t) n);
    }
    close(fd);
}

void auth_block_signals(void)
{
    static const int sigs[] = { SIGINT, SIGQUIT, SIGTSTP, SIGHUP, SIGTERM, SIGPIPE, SIGALRM, SIGTTOU, SIGTTIN };
    sigset_t set;
    size_t i;

    sigemptyset(&set);
    for (i = 0; i < sizeof sigs / sizeof *sigs; i++)
        sigaddset(&set, sigs[i]);
    sigprocmask(SIG_BLOCK, &set, NULL);
}
