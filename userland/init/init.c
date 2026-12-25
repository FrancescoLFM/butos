/*
 * /sbin/init (pid 1).
 *
 *  - opens /dev/console as fd 0, 1, 2 and sets the host name from /etc/hostname;
 *  - runs "/bin/sh /etc/rc" and waits for it (on a test image without
 *    /etc/rc, runs /test/run instead);
 *  - then keeps a login session on the console: a new session with the
 *    console as controlling terminal running "/bin/sh -l" (argv[0] "-sh") as
 *    root, respawned when it exits (/etc/rc also runs in its own session on
 *    the console);
 *  - reaps every orphan (pid 1 semantics);
 *  - SIGTERM reboots, SIGUSR1 halts, SIGUSR2 powers off: every process gets
 *    SIGTERM, then SIGKILL, the filesystems are synced and reboot(2) is called.
 *
 * Run by hand ("init 0" / "init 6" / "init halt"), it signals pid 1.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define CONSOLE     "/dev/console"
#define SHELL       "/bin/sh"
#define RC          "/etc/rc"
#define TEST_RUNNER "/test/run"
#define PATH_DEFAULT "/bin:/usr/bin:/sbin:/usr/sbin"

static volatile sig_atomic_t shutdown_cmd;

static void on_shutdown(int sig)
{
    if (sig == SIGTERM)
        shutdown_cmd = RB_AUTOBOOT;
    else if (sig == SIGUSR1)
        shutdown_cmd = RB_HALT_SYSTEM;
    else
        shutdown_cmd = RB_POWER_OFF;
}

static void on_child(int sig)
{
    (void) sig;
}

static void handle(int sig, void (*fn)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = fn;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;    /* waitpid/nanosleep return EINTR: shutdown is noticed at once */
    sigaction(sig, &sa, NULL);
}

static int exists(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0;
}

static void open_console(void)
{
    int fd = open(CONSOLE, O_RDWR | O_NOCTTY);

    if (fd < 0)
        return;
    for (int i = 0; i < 3; i++)
        if (fd != i)
            dup2(fd, i);
    if (fd > 2)
        close(fd);
}

static void set_hostname(void)
{
    char buf[256];
    FILE *f = fopen("/etc/hostname", "r");
    size_t n;

    if (f == NULL)
        return;
    if (fgets(buf, sizeof(buf), f) != NULL) {
        n = strcspn(buf, " \t\r\n");
        buf[n] = '\0';
        if (n > 0 && sethostname(buf, n) < 0)
            fprintf(stderr, "init: sethostname: %s\n", strerror(errno));
    }
    fclose(f);
}

/* Child side: default signals, environment of a root session */
static void child_setup(void)
{
    static const int sigs[] = { SIGTERM, SIGUSR1, SIGUSR2, SIGCHLD, SIGINT, SIGHUP, SIGQUIT, SIGTSTP };
    sigset_t none;

    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
        signal(sigs[i], SIG_DFL);
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
}

static void reap_orphans(void)
{
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
}

/* Waits for pid, reaping anything else that exits; -1 if a shutdown was requested */
static int wait_for(pid_t pid)
{
    int status;

    for (;;) {
        pid_t r = waitpid(-1, &status, 0);

        if (r == pid)
            return status;
        if (r < 0 && errno == ECHILD)
            return 0;
        if (shutdown_cmd)
            return -1;
    }
}

static pid_t spawn(const char *path, char *const argv[], int login)
{
    pid_t pid = fork();

    if (pid < 0) {
        fprintf(stderr, "init: fork: %s\n", strerror(errno));
        return -1;
    }
    if (pid == 0) {
        child_setup();
        /* A new session with the console as its controlling terminal, so the
           job control signals of the console reach it (init never has one) */
        setsid();
        {
            int fd = open(CONSOLE, O_RDWR);

            if (fd >= 0) {
                ioctl(fd, TIOCSCTTY, 1);
                for (int i = 0; i < 3; i++)
                    dup2(fd, i);
                if (fd > 2)
                    close(fd);
            }
            tcsetpgrp(0, getpid());
        }
        if (login && chdir(getenv("HOME") ? getenv("HOME") : "/") < 0)
            (void) !chdir("/");
        execv(path, argv);
        fprintf(stderr, "init: can't execute %s: %s\n", path, strerror(errno));
        _exit(127);
    }
    return pid;
}

static void do_shutdown(int cmd)
{
    struct timespec ts = { 0, 100000000 };

    printf("\ninit: the system is going down (%s)\n",
           cmd == RB_AUTOBOOT ? "reboot" : cmd == RB_HALT_SYSTEM ? "halt" : "power off");
    fflush(stdout);
    kill(-1, SIGTERM);
    kill(-1, SIGCONT);
    for (int i = 0; i < 20; i++) {
        reap_orphans();
        if (kill(-1, 0) < 0 && errno == ESRCH)
            break;
        nanosleep(&ts, NULL);
    }
    kill(-1, SIGKILL);
    reap_orphans();
    sync();
    reboot(cmd);
    /* reboot failed (or returned for halt): stay around reaping */
    for (;;) {
        pause();
        reap_orphans();
    }
}

/* "init 0", "init 6", "init halt": ask pid 1 */
static int telinit(const char *what)
{
    int sig;

    if (strcmp(what, "0") == 0 || strcmp(what, "poweroff") == 0)
        sig = SIGUSR2;
    else if (strcmp(what, "6") == 0 || strcmp(what, "reboot") == 0)
        sig = SIGTERM;
    else if (strcmp(what, "halt") == 0)
        sig = SIGUSR1;
    else {
        fprintf(stderr, "usage: init 0|6|halt|poweroff|reboot\n");
        return 2;
    }
    if (kill(1, sig) < 0) {
        perror("init: kill");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    time_t started;

    if (getpid() != 1) {
        if (argc > 1)
            return telinit(argv[1]);
        fprintf(stderr, "init: must be run as process 1\n");
        return 1;
    }

    open_console();
    handle(SIGTERM, on_shutdown);
    handle(SIGUSR1, on_shutdown);
    handle(SIGUSR2, on_shutdown);
    handle(SIGCHLD, on_child);
    signal(SIGINT, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);

    setenv("PATH", PATH_DEFAULT, 1);
    setenv("HOME", "/", 1);
    setenv("TERM", "vt100", 1);
    set_hostname();

    if (exists(SHELL) && exists(RC)) {
        char *rc_argv[] = { "sh", RC, NULL };
        pid_t pid = spawn(SHELL, rc_argv, 0);

        if (pid > 0)
            wait_for(pid);
    } else if (exists(TEST_RUNNER)) {
        char *test_argv[] = { "run", NULL };
        pid_t pid = spawn(TEST_RUNNER, test_argv, 0);

        if (pid > 0)
            wait_for(pid);
    }

    /* The login session */
    setenv("HOME", "/root", 1);
    setenv("USER", "root", 1);
    setenv("LOGNAME", "root", 1);
    setenv("SHELL", SHELL, 1);
    if (!exists("/root"))
        mkdir("/root", 0700);
    for (;;) {
        char *sh_argv[] = { "-sh", NULL };
        pid_t pid;

        if (shutdown_cmd)
            do_shutdown(shutdown_cmd);
        if (!exists(SHELL)) {
            fprintf(stderr, "init: no %s, nothing to run\n", SHELL);
            while (!shutdown_cmd) {
                pause();
                reap_orphans();
            }
            continue;
        }
        started = time(NULL);
        pid = spawn(SHELL, sh_argv, 1);
        if (pid < 0 || wait_for(pid) < 0 || shutdown_cmd)
            continue;
        if (time(NULL) - started < 2) {
            /* The shell died at once: don't spin */
            struct timespec ts = { 1, 0 };

            nanosleep(&ts, NULL);
        }
    }
}
