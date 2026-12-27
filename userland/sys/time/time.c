/*
 * time - run a command and report the time it took
 *
 *   time [-p] command [argument...]
 *
 * Prints "real", "user" and "sys" seconds on stderr (POSIX -p format).
 * Exit status: the command's, 126 if it can't run, 127 if not found.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
    struct timespec t0, t1;
    struct rusage ru;
    pid_t pid;
    int st = 0, i = 1;
    double real;

    if (i < argc && strcmp(argv[i], "-p") == 0)
        i++;
    if (i < argc && strcmp(argv[i], "--") == 0)
        i++;
    if (i >= argc) {
        fprintf(stderr, "Usage: time [-p] command [argument...]\n");
        return 2;
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    pid = fork();
    if (pid < 0) {
        perror("time: fork");
        return 1;
    }
    if (pid == 0) {
        execvp(argv[i], argv + i);
        fprintf(stderr, "time: %s: %s\n", argv[i], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    /* The command gets the signals, time just reports */
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    memset(&ru, 0, sizeof(ru));
    while (wait4(pid, &st, 0, &ru) < 0) {
        if (errno != EINTR) {
            perror("time: wait");
            return 1;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    real = (double) (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    fprintf(stderr, "real %.2f\nuser %.2f\nsys %.2f\n", real,
            ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6,
            ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6);
    if (WIFSIGNALED(st)) {
        signal(WTERMSIG(st), SIG_DFL);
        raise(WTERMSIG(st));
        return 128 + WTERMSIG(st);
    }
    return WEXITSTATUS(st);
}
