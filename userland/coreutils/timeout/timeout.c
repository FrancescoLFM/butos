/*
 * timeout [-p] [-k duration] [-s signal] duration utility [argument...]
 * Runs utility and sends it signal (TERM) when duration (seconds,
 * fractions and s/m/h/d suffixes allowed) expires; -k sends KILL that
 * much later if it is still running. Exit status: 124 on timeout (unless
 * -p/--preserve-status), 125 if timeout fails, 126/127 if utility can't
 * be run or found, else the status of utility.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "usage: timeout [-p] [-k duration] [-s signal] duration utility [argument...]\n"

static double now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec + (double) ts.tv_nsec / 1e9;
}

/* Waits for pid up to limit seconds (limit < 0: forever): 1 if it exited */
static int wait_until(pid_t pid, double limit, int *status)
{
    double end = now() + limit;

    for (;;) {
        pid_t r = waitpid(pid, status, WNOHANG);
        double left;
        struct timespec ts;

        if (r == pid)
            return 1;
        if (r < 0 && errno != EINTR)
            return -1;
        left = end - now();
        if (limit >= 0 && left <= 0)
            return 0;
        if (limit < 0 || left > 0.02)
            left = 0.02;
        ts.tv_sec = 0;
        ts.tv_nsec = (long) (left * 1e9);
        nanosleep(&ts, NULL);
    }
}

int main(int argc, char *argv[])
{
    int sig = SIGTERM, preserve = 0, st, i = 1, timed_out = 0, fds[2];
    double duration, kill_after = -1;
    pid_t pid;

    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "-p") == 0 || strcmp(a, "--preserve-status") == 0) {
            preserve = 1;
        } else if ((a[1] == 's' || a[1] == 'k') && (a[2] || i + 1 < argc)) {
            const char *v = a[2] ? a + 2 : argv[++i];
            if (a[1] == 's' && (sig = cu_parse_signal(v)) < 0) {
                fprintf(stderr, "timeout: invalid signal '%s'\n", v);
                return 125;
            }
            if (a[1] == 'k' && cu_parse_duration(v, &kill_after) < 0) {
                fprintf(stderr, "timeout: invalid time interval '%s'\n", v);
                return 125;
            }
        } else {
            fputs(USAGE, stderr);
            return 125;
        }
    }
    if (argc - i < 2) {
        fputs(USAGE, stderr);
        return 125;
    }
    if (cu_parse_duration(argv[i], &duration) < 0) {
        fprintf(stderr, "timeout: invalid time interval '%s'\n", argv[i]);
        return 125;
    }
    i++;

    /* A close-on-exec pipe reports exec failures */
    if (pipe2(fds, O_CLOEXEC) < 0) {
        perror("timeout: pipe");
        return 125;
    }
    pid = fork();
    if (pid < 0) {
        perror("timeout: fork");
        return 125;
    }
    if (pid == 0) {
        int e;
        close(fds[0]);
        execvp(argv[i], argv + i);
        e = errno;
        fprintf(stderr, "timeout: %s: %s\n", argv[i], strerror(e));
        (void) !write(fds[1], &e, sizeof e);
        _exit(e == ENOENT ? 127 : 126);
    }
    close(fds[1]);
    {
        int e;
        ssize_t n = read(fds[0], &e, sizeof e);
        close(fds[0]);
        if (n == (ssize_t) sizeof e) {
            waitpid(pid, &st, 0);
            return e == ENOENT ? 127 : 126;
        }
    }

    if (wait_until(pid, duration == 0 ? -1 : duration, &st) == 0) {
        timed_out = 1;
        kill(pid, sig);
        if (sig != SIGKILL)
            kill(pid, SIGCONT);
        if (kill_after >= 0 && wait_until(pid, kill_after, &st) == 0) {
            kill(pid, SIGKILL);
            wait_until(pid, -1, &st);
        } else if (kill_after < 0) {
            wait_until(pid, -1, &st);
        }
    }
    if (timed_out && !preserve)
        return 124;
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    if (WIFSIGNALED(st))
        return 128 + WTERMSIG(st);
    return 125;
}
