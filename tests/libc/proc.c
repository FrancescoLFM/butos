/* fork, exec family, wait, posix_spawn */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include "t.h"

extern char **environ;

static int run_wait(pid_t pid)
{
    int st = -1;
    if (waitpid(pid, &st, 0) != pid)
        return -1;
    return st;
}

static void forks(void)
{
    pid_t pid, parent = getpid(), kids[5];
    int st, i, p[2], sum = 0;
    char c;

    pid = fork();
    if (pid == 0)
        _exit(42);
    CHECK(pid > 0, "fork");
    st = run_wait(pid);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 42, "exit status %#x", st);

    for (i = 0; i < 5; i++) {
        kids[i] = fork();
        if (kids[i] == 0)
            _exit(i + 1);
    }
    for (i = 0; i < 5; i++) {
        pid = wait(&st);
        CHECK(pid > 0 && WIFEXITED(st), "wait %d", i);
        sum += WEXITSTATUS(st);
    }
    CHECK(sum == 15, "sum of statuses %d", sum);
    CHECK(wait(&st) == -1 && errno == ECHILD, "no more children");

    CHECK(pipe(p) == 0, "pipe");
    pid = fork();
    if (pid == 0) {
        char ok = getppid() == parent ? 'y' : 'n';
        close(p[0]);
        write(p[1], &ok, 1);
        _exit(0);
    }
    close(p[1]);
    CHECK(read(p[0], &c, 1) == 1 && c == 'y', "getppid in child");
    close(p[0]);
    run_wait(pid);

    /* WNOHANG while the child blocks on a pipe */
    pipe(p);
    pid = fork();
    if (pid == 0) {
        close(p[1]);
        read(p[0], &c, 1);
        _exit(3);
    }
    close(p[0]);
    CHECK(waitpid(pid, &st, WNOHANG) == 0, "WNOHANG on a live child");
    write(p[1], "x", 1);
    close(p[1]);
    st = run_wait(pid);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 3, "child released");

    /* copy-on-write: the child's writes stay in the child */
    {
        static int shared = 1;
        pid = fork();
        if (pid == 0) {
            shared = 2;
            _exit(shared);
        }
        st = run_wait(pid);
        CHECK(shared == 1 && WEXITSTATUS(st) == 2, "fork copies memory");
    }
}

static void execs(void)
{
    pid_t pid;
    int st, p[2];
    char buf[64];
    ssize_t n;

    pid = fork();
    if (pid == 0) {
        char *argv[] = { "helper", "exit", "7", NULL };
        execv("bin/helper", argv);
        _exit(99);
    }
    st = run_wait(pid);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 7, "execv status %#x", st);

    pid = fork();
    if (pid == 0) {
        setenv("PATH", "/nonexistent:bin", 1);
        execlp("helper", "helper", "exit", "9", (char *) NULL);
        _exit(99);
    }
    st = run_wait(pid);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 9, "execlp PATH search %#x", st);

    pipe(p);
    pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        close(p[0]);
        close(p[1]);
        execl("bin/helper", "helper", "echo", "a", "b c", (char *) NULL);
        _exit(99);
    }
    close(p[1]);
    n = read(p[0], buf, sizeof buf - 1);
    buf[n > 0 ? n : 0] = 0;
    close(p[0]);
    run_wait(pid);
    CHECK(!strcmp(buf, "a b c\n"), "child output through pipe: %s", buf);

    {
        char *argv[] = { "nothing", NULL };
        CHECK(execv("/no/such/file", argv) == -1 && errno == ENOENT, "execv ENOENT");
    }
}

static void spawns(void)
{
    posix_spawn_file_actions_t fa;
    pid_t pid;
    int st, p[2], r;
    char buf[64];
    ssize_t n;
    char *argv1[] = { "helper", "exit", "5", NULL };
    char *argv2[] = { "helper", "echo", "spawned", NULL };
    char *argv3[] = { "missing", NULL };

    r = posix_spawn(&pid, "bin/helper", NULL, NULL, argv1, environ);
    CHECK(r == 0, "posix_spawn %d", r);
    st = run_wait(pid);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 5, "spawned status %#x", st);

    pipe(p);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    r = posix_spawn(&pid, "bin/helper", &fa, NULL, argv2, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    CHECK(r == 0, "posix_spawn with file actions %d", r);
    n = read(p[0], buf, sizeof buf - 1);
    buf[n > 0 ? n : 0] = 0;
    close(p[0]);
    run_wait(pid);
    CHECK(!strcmp(buf, "spawned\n"), "spawn output %s", buf);

    r = posix_spawn(&pid, "/no/such/program", NULL, NULL, argv3, environ);
    CHECK(r == ENOENT, "posix_spawn missing -> %d", r);
}

int main(void)
{
    forks();
    execs();
    spawns();
    return t_done("proc");
}
