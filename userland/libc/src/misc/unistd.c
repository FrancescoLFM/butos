/* Assorted <unistd.h> helpers: tty names, sysconf, login names */

#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <dirent.h>
#include <termios.h>
#include <signal.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/butos.h>

int isatty(int fd)
{
    struct termios t;
    return ioctl(fd, TCGETS, &t) == 0;
}

/* Looks for the device node of a terminal in a directory: 1 if it's there */
static int find_tty(const char *dir, const struct stat *st, char *path, size_t size)
{
    struct stat dst;
    struct dirent *de;
    DIR *d = opendir(dir);
    int found = 0;

    if (!d)
        return 0;
    while (!found && (de = readdir(d))) {
        if (de->d_name[0] == '.')
            continue;
        snprintf(path, size, "%s/%s", dir, de->d_name);
        /* lstat: not /dev/stdin and the like */
        found = lstat(path, &dst) == 0 && S_ISCHR(dst.st_mode) && dst.st_rdev == st->st_rdev &&
                dst.st_ino == st->st_ino;
    }
    closedir(d);
    return found;
}

int ttyname_r(int fd, char *buf, size_t size)
{
    struct stat st;
    char path[PATH_MAX];

    if (!isatty(fd))
        return errno == EBADF ? EBADF : ENOTTY;
    if (fstat(fd, &st) < 0)
        return errno;
    if (find_tty("/dev", &st, path, sizeof path) || find_tty("/dev/pts", &st, path, sizeof path)) {
        if (strlen(path) >= size)
            return ERANGE;
        strcpy(buf, path);
        return 0;
    }
    if (size < sizeof "/dev/console")
        return ERANGE;
    strcpy(buf, "/dev/console");
    return 0;
}

char *ttyname(int fd)
{
    static char buf[TTY_NAME_MAX + 32];
    int e = ttyname_r(fd, buf, sizeof buf);
    if (e) {
        errno = e;
        return NULL;
    }
    return buf;
}

pid_t tcgetsid(int fd)
{
    pid_t pg;
    if (ioctl(fd, TIOCGPGRP, &pg) < 0)
        return -1;
    return getsid(pg);
}

long sysconf(int name)
{
    switch (name) {
    case _SC_ARG_MAX: return ARG_MAX;
    case _SC_CHILD_MAX: return CHILD_MAX;
    case _SC_CLK_TCK: return 100;
    case _SC_NGROUPS_MAX: return NGROUPS_MAX;
    case _SC_OPEN_MAX: return OPEN_MAX;
    case _SC_STREAM_MAX: return OPEN_MAX;
    case _SC_TZNAME_MAX: return TZNAME_MAX;
    case _SC_JOB_CONTROL: return 1;
    case _SC_SAVED_IDS: return 1;
    case _SC_VERSION: return _POSIX_VERSION;
    case _SC_2_VERSION: return _POSIX2_VERSION;
    case _SC_PAGESIZE: return 4096;
    case _SC_RE_DUP_MAX: return RE_DUP_MAX;
    case _SC_LINE_MAX: return LINE_MAX;
    case _SC_IOV_MAX: return IOV_MAX;
    case _SC_GETPW_R_SIZE_MAX: return 512;
    case _SC_GETGR_R_SIZE_MAX: return 2048;
    case _SC_LOGIN_NAME_MAX: return LOGIN_NAME_MAX;
    case _SC_TTY_NAME_MAX: return TTY_NAME_MAX;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN: return 1;
    case _SC_PHYS_PAGES:
    case _SC_AVPHYS_PAGES: {
        struct butos_meminfo mi;
        if (butos_meminfo(&mi) < 0)
            return -1;
        return (long) ((name == _SC_PHYS_PAGES ? mi.total_kb : mi.free_kb) / 4);
    }
    case _SC_SYMLOOP_MAX: return SYMLOOP_MAX;
    case _SC_HOST_NAME_MAX: return HOST_NAME_MAX;
    case _SC_MONOTONIC_CLOCK: return _POSIX_MONOTONIC_CLOCK;
    case _SC_TIMERS: return _POSIX_TIMERS;
    case _SC_BC_BASE_MAX: return BC_BASE_MAX;
    case _SC_BC_DIM_MAX: return BC_DIM_MAX;
    case _SC_BC_SCALE_MAX: return BC_SCALE_MAX;
    case _SC_BC_STRING_MAX: return BC_STRING_MAX;
    case _SC_EXPR_NEST_MAX: return EXPR_NEST_MAX;
    case _SC_COLL_WEIGHTS_MAX: return COLL_WEIGHTS_MAX;
    }
    errno = EINVAL;
    return -1;
}

long fpathconf(int fd, int name)
{
    (void) fd;
    switch (name) {
    case _PC_LINK_MAX: return LINK_MAX;
    case _PC_MAX_CANON: return MAX_CANON;
    case _PC_MAX_INPUT: return MAX_INPUT;
    case _PC_NAME_MAX: return NAME_MAX;
    case _PC_PATH_MAX: return PATH_MAX;
    case _PC_PIPE_BUF: return PIPE_BUF;
    case _PC_CHOWN_RESTRICTED: return 1;
    case _PC_NO_TRUNC: return 1;
    case _PC_VDISABLE: return 0;
    case _PC_FILESIZEBITS: return FILESIZEBITS;
    case _PC_SYMLINK_MAX: return -1;
    }
    errno = EINVAL;
    return -1;
}

long pathconf(const char *path, int name)
{
    (void) path;
    return fpathconf(-1, name);
}

size_t confstr(int name, char *buf, size_t len)
{
    const char *s;

    if (name != _CS_PATH) {
        errno = EINVAL;
        return 0;
    }
    s = "/bin:/usr/bin";
    if (len)
        snprintf(buf, len, "%s", s);
    return strlen(s) + 1;
}

int getdtablesize(void)
{
    return OPEN_MAX;
}

char *getlogin(void)
{
    static char name[LOGIN_NAME_MAX];
    const char *s = getenv("LOGNAME");

    if (!s || !*s) {
        struct passwd *pw = getpwuid(geteuid());
        s = pw ? pw->pw_name : "root";
    }
    snprintf(name, sizeof name, "%s", s);
    return name;
}

int getlogin_r(char *buf, size_t size)
{
    char *s = getlogin();
    if (strlen(s) >= size)
        return ERANGE;
    strcpy(buf, s);
    return 0;
}

char *getpass(const char *prompt)
{
    static char buf[128];
    struct termios t, old;
    int fd = open("/dev/tty", O_RDWR | O_CLOEXEC), havetty;
    ssize_t n = 0;
    char c;

    if (fd < 0)
        fd = 0;
    havetty = tcgetattr(fd, &t) == 0;
    if (havetty) {
        old = t;
        t.c_lflag &= ~(tcflag_t) (ECHO | ISIG);
        t.c_lflag |= ICANON;
        tcsetattr(fd, TCSAFLUSH, &t);
    }
    write(fd ? fd : 2, prompt, strlen(prompt));
    while (n < (ssize_t) sizeof buf - 1 && read(fd, &c, 1) == 1 && c != '\n')
        buf[n++] = c;
    buf[n] = 0;
    if (havetty) {
        tcsetattr(fd, TCSAFLUSH, &old);
        write(fd ? fd : 2, "\n", 1);
    }
    if (fd > 0)
        close(fd);
    return buf;
}

/* No password hashing: returns the key unchanged (prefixed by the salt) */
char *crypt(const char *key, const char *salt)
{
    static char buf[256];
    snprintf(buf, sizeof buf, "%.2s%s", salt ? salt : "", key);
    return buf;
}

int daemon(int nochdir, int noclose)
{
    pid_t pid = fork();

    if (pid < 0)
        return -1;
    if (pid > 0)
        _exit(0);
    if (setsid() < 0)
        return -1;
    if (!nochdir)
        chdir("/");
    if (!noclose) {
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) {
            dup2(fd, 0);
            dup2(fd, 1);
            dup2(fd, 2);
            if (fd > 2)
                close(fd);
        }
    }
    return 0;
}

int vhangup(void)
{
    return 0;
}
