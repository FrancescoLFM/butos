/* fork, exec, pipes, wait, signals from a tcc-compiled program */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t got;

static void on_usr1(int sig)
{
    got = sig;
}

int main(int argc, char **argv)
{
    int fds[2], st;
    char buf[64];
    ssize_t n;
    pid_t pid;
    struct sigaction sa;

    if (argc > 1) {         /* child mode: echo the argument */
        printf("child says %s\n", argv[1]);
        return 7;
    }

    if (pipe(fds) < 0)
        return 1;
    pid = fork();
    if (pid == 0) {
        close(fds[0]);
        write(fds[1], "through the pipe", 16);
        _exit(3);
    }
    close(fds[1]);
    n = read(fds[0], buf, sizeof(buf) - 1);
    buf[n > 0 ? n : 0] = '\0';
    close(fds[0]);
    waitpid(pid, &st, 0);
    printf("read '%s', child exit %d\n", buf, WEXITSTATUS(st));

    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        execl(argv[0], argv[0], "hi", (char *) NULL);
        _exit(127);
    }
    waitpid(pid, &st, 0);
    printf("exec child exit %d\n", WEXITSTATUS(st));

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_usr1;
    sigaction(SIGUSR1, &sa, NULL);
    kill(getpid(), SIGUSR1);
    printf("signal %s\n", got == SIGUSR1 ? "caught" : "missed");

    pid = fork();
    if (pid == 0) {
        pause();
        _exit(0);
    }
    kill(pid, SIGTERM);
    waitpid(pid, &st, 0);
    printf("killed by %d\n", WIFSIGNALED(st) ? WTERMSIG(st) : -1);
    return 0;
}
