/* environment: getenv/setenv/putenv/unsetenv, inherited through exec */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "t.h"

extern char **environ;

static int helper(char *const envp[], const char *name, const char *value)
{
    pid_t pid = fork();
    int st = -1;

    if (pid == 0) {
        char *argv[] = { "helper", "env", (char *) name, (char *) value, NULL };
        if (envp)
            execve("bin/helper", argv, envp);
        else
            execv("bin/helper", argv);
        _exit(99);
    }
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int main(void)
{
    static char put[] = "BUTOS_PUT=putenv";
    char *custom[] = { "ONLY=this", NULL };
    int n = 0;
    char **e;

    CHECK(setenv("BUTOS_TEST", "value 1", 1) == 0 && !strcmp(getenv("BUTOS_TEST"), "value 1"), "setenv");
    for (e = environ; *e; e++)
        n += !strcmp(*e, "BUTOS_TEST=value 1");
    CHECK(n == 1, "environ has the variable once");
    CHECK(helper(NULL, "BUTOS_TEST", "value 1") == 0, "inherited by execv");
    CHECK(putenv(put) == 0 && !strcmp(getenv("BUTOS_PUT"), "putenv"), "putenv");
    put[10] = 'P';  /* putenv keeps the string itself */
    CHECK(!strcmp(getenv("BUTOS_PUT"), "Putenv"), "putenv aliasing");
    CHECK(helper(NULL, "BUTOS_PUT", "Putenv") == 0, "putenv inherited");
    CHECK(helper(custom, "ONLY", "this") == 0, "execve with explicit envp");
    CHECK(helper(custom, "BUTOS_TEST", "-") == 0, "explicit envp replaces the environment");
    CHECK(unsetenv("BUTOS_TEST") == 0 && !getenv("BUTOS_TEST"), "unsetenv");
    CHECK(helper(NULL, "BUTOS_TEST", "-") == 0, "unset not inherited");
    CHECK(clearenv() == 0 && !getenv("BUTOS_PUT") && (!environ || !*environ), "clearenv");
    CHECK(setenv("AFTER", "clear", 1) == 0 && helper(NULL, "AFTER", "clear") == 0, "setenv after clearenv");
    return t_done("env");
}
