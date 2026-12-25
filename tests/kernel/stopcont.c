/* Job control: SIGSTOP/SIGCONT, WUNTRACED/WCONTINUED, SIGTSTP default */
#include "rt.h"

static int counter(void *arg)
{
    (void) arg;
    for (;;)
        sleep_ms(10);
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    int status;
    pid_t pid;

    (void) argc;
    (void) argv;
    (void) envp;

    pid = spawn(counter, NULL);
    sleep_ms(50);
    CHECK_EQ(sc2(kill, pid, SIGSTOP), 0);
    CHECK_EQ(sc3(waitpid, pid, &status, WUNTRACED), pid);
    CHECK(WIFSTOPPED(status));
    CHECK_EQ(WSTOPSIG(status), SIGSTOP);
    /* Reported once */
    CHECK_EQ(sc3(waitpid, pid, &status, WUNTRACED | WNOHANG), 0);

    /* Signals other than SIGKILL/SIGCONT stay pending while stopped */
    CHECK_EQ(sc2(kill, pid, SIGTERM), 0);
    sleep_ms(50);
    CHECK_EQ(sc3(waitpid, pid, &status, WNOHANG), 0);

    CHECK_EQ(sc2(kill, pid, SIGCONT), 0);
    CHECK_EQ(sc3(waitpid, pid, &status, WCONTINUED | WUNTRACED), pid);
    /* Either the continue report or the SIGTERM death, depending on timing */
    if (WIFCONTINUED(status))
        status = wait_for(pid);
    CHECK(WIFSIGNALED(status));
    CHECK_EQ(WTERMSIG(status), SIGTERM);

    /* SIGTSTP stops by default, SIGKILL kills a stopped process */
    pid = spawn(counter, NULL);
    sleep_ms(30);
    CHECK_EQ(sc2(kill, pid, SIGTSTP), 0);
    CHECK_EQ(sc3(waitpid, pid, &status, WUNTRACED), pid);
    CHECK(WIFSTOPPED(status));
    CHECK_EQ(WSTOPSIG(status), SIGTSTP);
    CHECK_EQ(sc2(kill, pid, SIGKILL), 0);
    status = wait_for(pid);
    CHECK(WIFSIGNALED(status));
    CHECK_EQ(WTERMSIG(status), SIGKILL);
    return 0;
}
