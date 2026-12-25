/* timeout, nohup, nice, tail -f */

#include "cut.h"
#include <time.h>

static long elapsed_ms(const struct timespec *a)
{
    struct timespec b;

    clock_gettime(CLOCK_MONOTONIC, &b);
    return (b.tv_sec - a->tv_sec) * 1000 + (b.tv_nsec - a->tv_nsec) / 1000000;
}

static void timeout(void)
{
    struct timespec t0;
    long ms;

    clock_gettime(CLOCK_MONOTONIC, &t0);
    OUT("", 124, NULL, B("timeout"), "0.3", B("sleep"), "10");
    ms = elapsed_ms(&t0);
    CHECK(ms >= 250 && ms < 3000, "timeout 0.3 took %ld ms", ms);
    OUT("", 0, NULL, B("timeout"), "5", B("true"));
    OUT("", 1, NULL, B("timeout"), "5", B("false"));
    OUT("hi\n", 0, NULL, B("timeout"), "5", B("echo"), "hi");
    OUT("", 124, NULL, B("timeout"), "-s", "KILL", "0.2", B("sleep"), "10");
    OUT("", 124, NULL, B("timeout"), "-s", "INT", "0.2", B("sleep"), "10");
    OUT("", 128 + 15, NULL, B("timeout"), "-p", "0.2", B("sleep"), "10");
    OUT("", 128 + 9, NULL, B("timeout"), "-p", "-s", "9", "0.2", B("sleep"), "10");
    OUT("", 0, NULL, B("timeout"), "0", B("true"));
    ERR("No such file", 127, NULL, B("timeout"), "1", "/no/such/cmd");
    ERR(NULL, 126, NULL, B("timeout"), "1", "/etc");
    ERR("invalid time interval", 125, NULL, B("timeout"), "abc", B("true"));
    ERR("invalid signal", 125, NULL, B("timeout"), "-s", "NOPE", "1", B("true"));
    ERR("usage", 125, NULL, B("timeout"), "1");
}

static void nohup_nice(void)
{
    OUT("hi\n", 0, NULL, B("nohup"), B("echo"), "hi");
    OUT("", 1, NULL, B("nohup"), B("false"));
    ERR("No such file", 127, NULL, B("nohup"), "/no/such/cmd");
    ERR("usage", 127, NULL, B("nohup"));
    OUT("x\n", 0, NULL, B("nice"), B("echo"), "x");
    OUT("x\n", 0, NULL, B("nice"), "-n", "5", B("echo"), "x");
    OUT("x\n", 0, NULL, B("nice"), "-5", B("echo"), "x");
    ERR("No such file", 127, NULL, B("nice"), "/no/such/cmd");
    ERR("invalid increment", 125, NULL, B("nice"), "-n", "x", B("true"));
}

static void tail_follow(void)
{
    const char *path = "/tmp/cutf.txt";
    int fds[2], fd, st;
    char buf[256];
    size_t got = 0;
    pid_t pid;
    struct timespec t0;

    prog_write_file(path, "first\n");
    prog_checks++;
    if (pipe(fds) < 0)
        return;
    pid = fork();
    if (pid == 0) {
        dup2(fds[1], 1);
        close(fds[0]);
        close(fds[1]);
        execl(B("tail"), "tail", "-f", "-n", "1", path, (char *) NULL);
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    /* Wait for the first line, append, wait for the appended data */
    for (int phase = 0; phase < 2; phase++) {
        const char *want = phase == 0 ? "first\n" : "first\nmore data\n";
        while (elapsed_ms(&t0) < 5000 && (got < strlen(want) || memcmp(buf, want, strlen(want)) != 0)) {
            ssize_t n = read(fds[0], buf + got, sizeof buf - 1 - got);
            struct timespec ts = { 0, 20000000 };
            if (n > 0)
                got += (size_t) n;
            else
                nanosleep(&ts, NULL);
        }
        buf[got] = '\0';
        if (phase == 0) {
            fd = open(path, O_WRONLY | O_APPEND);
            (void) !write(fd, "more data\n", 10);
            close(fd);
        }
    }
    kill(pid, SIGTERM);
    waitpid(pid, &st, 0);
    close(fds[0]);
    if (strcmp(buf, "first\nmore data\n") != 0) {
        prog_failed++;
        printf("FAIL tail -f: got [%s]\n", buf);
    }
    /* -f is ignored on a pipe: tail ends */
    OUT("b\n", 0, "a\nb\n", B("timeout"), "5", B("tail"), "-f", "-n", "1");
    unlink(path);
}

int main(void)
{
    timeout();
    nohup_nice();
    tail_follow();
    return prog_done("procs");
}
