/* fork/exit/waitpid: exit codes, independent memory, WNOHANG, zombies, many children, ECHILD */
#include "rt.h"

static int value = 1;

static int exit_code(void *arg)
{
    return (int) (long) arg;
}

static int modify(void *arg)
{
    (void) arg;
    value = 2;
    return value == 2 ? 0 : 1;
}

static int sleeper(void *arg)
{
    sleep_ms((long) arg);
    return 7;
}

static int parent_check(void *arg)
{
    return sc0(getppid) == (long) arg ? 0 : 1;
}

int main(int argc, char **argv, char **envp)
{
    int status;
    pid_t pid, pids[20];
    long r;

    (void) argc;
    (void) argv;
    (void) envp;

    for (long code = 0; code < 256; code += 51) {
        status = wait_for(spawn(exit_code, (void *) code));
        CHECK(WIFEXITED(status));
        CHECK_EQ(WEXITSTATUS(status), code);
    }
    /* exit() keeps only the low 8 bits */
    status = wait_for(spawn(exit_code, (void *) 0x1234));
    CHECK_EQ(WEXITSTATUS(status), 0x34);

    status = wait_for(spawn(modify, NULL));
    CHECK_EQ(status, 0);
    CHECK_EQ(value, 1);

    status = wait_for(spawn(parent_check, (void *) sc0(getpid)));
    CHECK_EQ(status, 0);

    /* WNOHANG on a running child, then the zombie keeps its status */
    pid = spawn(sleeper, (void *) 200);
    CHECK_EQ(sc3(waitpid, pid, &status, WNOHANG), 0);
    sleep_ms(400);
    r = sc3(waitpid, pid, &status, WNOHANG);
    CHECK_EQ(r, pid);
    CHECK_EQ(WEXITSTATUS(status), 7);
    CHECK_EQ(sc3(waitpid, pid, &status, 0), -ECHILD);

    /* Many children alive at the same time, reaped in any order */
    for (int i = 0; i < 20; i++)
        pids[i] = spawn(exit_code, (void *) (long) i);
    for (int i = 0; i < 20; i++) {
        r = sc3(waitpid, -1, &status, 0);
        CHECK(r > 0);
        for (int j = 0; j < 20; j++)
            if (pids[j] == r) {
                CHECK_EQ(WEXITSTATUS(status), j);
                pids[j] = -1;
            }
    }
    CHECK_EQ(sc3(waitpid, -1, &status, 0), -ECHILD);

    /* Many sequential forks: nothing must leak */
    for (int i = 0; i < 300; i++) {
        status = wait_for(spawn(exit_code, (void *) 3));
        CHECK_EQ(WEXITSTATUS(status), 3);
    }

    /* Orphans are adopted (and reaped) by init */
    pid = spawn(exit_code, (void *) 0);
    wait_for(pid);
    return 0;
}
