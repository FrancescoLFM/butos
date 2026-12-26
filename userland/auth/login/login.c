/*
 * login [-f] [-h host] [user]: start a session on this terminal
 *
 * Run as root by init on the console and by telnetd on a pseudo terminal.
 * -f       user has already proved who they are
 * -h host  where the user comes from, for the log
 *
 * Accounts without a password, and root, only get in from the terminals listed
 * in /etc/securetty: whoever sits there controls the machine anyway.
 */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include "auth.h"

#define TRIES       5
#define TIMEOUT     60          /* seconds to answer */

static const char *tty;

static void show(const char *path)
{
    FILE *f = fopen(path, "re");
    int c;

    while (f && (c = getc(f)) != EOF)
        putchar(c);
    if (f)
        fclose(f);
}

/* /etc/issue: \n host name, \l terminal, \s system, \r release, \m machine */
static void issue(void)
{
    FILE *f = fopen("/etc/issue", "re");
    struct utsname un;
    int c;

    uname(&un);
    while (f && (c = getc(f)) != EOF) {
        if (c != '\\') {
            putchar(c);
            continue;
        }
        switch (c = getc(f)) {
        case 'n': fputs(un.nodename, stdout); break;
        case 'l': fputs(tty, stdout); break;
        case 's': fputs(un.sysname, stdout); break;
        case 'r': fputs(un.release, stdout); break;
        case 'm': fputs(un.machine, stdout); break;
        case EOF: break;
        default: putchar(c);
        }
    }
    if (f)
        fclose(f);
}

static int secure_tty(void)
{
    FILE *f = fopen("/etc/securetty", "re");
    char line[64];
    int found = 0;

    while (f && !found && fgets(line, sizeof line, f)) {
        line[strcspn(line, " \t\n#")] = 0;
        found = *line && !strcmp(line, tty);
    }
    if (f)
        fclose(f);
    return found;
}

/* Takes the terminal away from whoever still has it open: programs left behind
   by the previous user would read what is typed now */
static void take_terminal(void)
{
    char path[64];
    int fd, i;

    if (fchown(0, 0, 0) < 0 || fchmod(0, 0600) < 0)
        return;
    if (getsid(0) != getpid())
        return;                     /* run by hand from a shell */
    snprintf(path, sizeof path, "/dev/%s", tty);
    signal(SIGHUP, SIG_IGN);
    if (ioctl(0, TIOCVHANGUP) < 0)
        return;
    fd = open(path, O_RDWR);
    if (fd < 0)
        _exit(1);
    for (i = 0; i < 3; i++)
        dup2(fd, i);
    if (fd > 2)
        close(fd);
    signal(SIGHUP, SIG_DFL);
}

/* A line from the terminal, which echoes it */
static int read_name(char *buf, size_t size)
{
    struct utsname un;

    for (;;) {
        struct pollfd p = { 0, POLLIN, 0 };
        ssize_t n;

        uname(&un);
        printf("%s login: ", un.nodename);
        fflush(stdout);
        if (poll(&p, 1, TIMEOUT * 1000) <= 0)
            return -1;
        n = read(0, buf, size - 1);
        if (n <= 0)
            return -1;
        if (buf[n - 1] != '\n')
            tcflush(0, TCIFLUSH);
        buf[n] = 0;
        buf[strcspn(buf, "\n")] = 0;
        if (*buf)
            return 0;
    }
}

static struct passwd *authenticate(const char *name, const char *host)
{
    struct passwd *pw = getpwnam(name);
    const char *p;
    int secure = secure_tty(), ok;

    if (pw)
        pw = auth_copy_pw(pw);
    if (pw && secure && auth_state(pw) == AUTH_NONE)
        return pw;
    /* The answer is the same, and takes as long, whatever is wrong */
    p = auth_read_password("Password: ", 0, TIMEOUT);
    ok = p && auth_check(pw, p) && (secure || pw->pw_uid != 0);
    if (p)
        explicit_bzero((char *) p, strlen(p));
    if (ok)
        return pw;
    auth_log("FAILED login%s%s on %s%s%s", pw ? " of " : "", pw ? name : " of an unknown user", tty,
             host ? " from " : "", host ? host : "");
    return NULL;
}

static void sane_terminal(void)
{
    struct termios t;

    if (tcgetattr(0, &t) < 0)
        return;
    t.c_iflag |= ICRNL | IXON;
    t.c_oflag |= OPOST | ONLCR;
    t.c_lflag |= ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | IEXTEN;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSAFLUSH, &t);
}

static void session(struct passwd *pw, const char *host)
{
    struct group *g = getgrnam("tty");
    struct stat st;
    char hush[256];

    auth_log("login of %s on %s%s%s", pw->pw_name, tty, host ? " from " : "", host ? host : "");
    if (fchown(0, pw->pw_uid, g ? g->gr_gid : pw->pw_gid) < 0 || fchmod(0, 0620) < 0)
        warn("%s", tty);
    auth_new_env(pw);
    umask(022);
    auth_become(pw);
    if (chdir(pw->pw_dir) < 0) {
        printf("No directory %s: logging in with HOME=/\n", pw->pw_dir);
        setenv("HOME", "/", 1);
        if (chdir("/") < 0)
            exit(1);
    }
    snprintf(hush, sizeof hush, "%s/.hushlogin", pw->pw_dir);
    if (stat(hush, &st) < 0)
        show("/etc/motd");
    fflush(stdout);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    auth_exec_shell(pw->pw_shell, 1, NULL);
}

int main(int argc, char *argv[])
{
    const char *host = NULL;
    char name[64] = "";
    int c, trusted = 0, tries;
    struct passwd *pw;

    while ((c = getopt(argc, argv, "fh:")) != -1) {
        switch (c) {
        case 'f': trusted = 1; break;
        case 'h': host = optarg; break;
        default:
            fprintf(stderr, "usage: login [-f] [-h host] [user]\n");
            return 1;
        }
    }
    if (getuid() != 0 || geteuid() != 0)
        errx(1, "only root can do that (to change user: su - user)");
    if (optind < argc)
        snprintf(name, sizeof name, "%s", argv[optind]);
    tty = ttyname(0);
    if (!tty)
        errx(1, "the standard input is not a terminal");
    tty = strdup(tty + (strncmp(tty, "/dev/", 5) ? 0 : 5));

    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    take_terminal();
    sane_terminal();

    if (trusted) {
        pw = getpwnam(name);
        if (!pw)
            errx(1, "user %s does not exist", name);
        session(auth_copy_pw(pw), host);
    }
    if (!*name) {
        issue();
        pw = getpwnam("root");
        if (pw && auth_state(pw) == AUTH_NONE && secure_tty())
            printf("Log in as root: it has no password yet, set one with passwd. Then make\n"
                   "yourself a user with adduser.\n\n");
    }
    for (tries = 0; tries < TRIES; tries++) {
        if (!*name && read_name(name, sizeof name) < 0)
            return 1;
        pw = authenticate(name, host);
        if (pw) {
            /* Shown and applied to everybody but root */
            if (pw->pw_uid != 0 && access("/etc/nologin", F_OK) == 0) {
                show("/etc/nologin");
                fflush(stdout);
                return 1;
            }
            session(pw, host);
        }
        *name = 0;
        sleep(2);
        printf("Login incorrect\n\n");
    }
    return 1;
}
