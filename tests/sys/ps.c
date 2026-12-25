/* ps: lists the test itself, formats and selections */
#include "systest.h"

static int has_line_with_pid(const char *out, int pid, int col)
{
    for (const char *l = out; l && *l; ) {
        int v[4] = {0}, n = sscanf(l, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]);

        if (n > col && v[col] == pid)
            return 1;
        l = strchr(l, '\n');
        if (l)
            l++;
    }
    return 0;
}

int main(void)
{
    int st, me = (int) getpid();
    char *out, exp[64], num[16];

    out = RUN(&st, "/bin/ps", "-e");
    CHECK(st == 0, "ps -e status %d", st);
    CHECK(strncmp(out, "  PID TTY", 9) == 0, "ps -e header: [%s]", out);
    CHECK(has_line_with_pid(out, me, 0), "ps -e misses pid %d: [%s]", me, out);
    CHECK(has_line_with_pid(out, 1, 0), "ps -e misses init: [%s]", out);
    free(out);

    out = RUN(&st, "/bin/ps");
    CHECK(st == 0 && has_line_with_pid(out, me, 0), "ps misses pid %d: [%s]", me, out);
    free(out);

    snprintf(num, sizeof(num), "%d", me);
    snprintf(exp, sizeof(exp), "%5d %5d\n", me, (int) getppid());
    EXPECT_OUT(exp, 0, NULL, "/bin/ps", "--no-headers", "-o", "pid,ppid", "-p", num);
    snprintf(exp, sizeof(exp), "%5d %5d\n", me, (int) getpgrp());
    EXPECT_OUT(exp, 0, NULL, "/bin/ps", "--no-headers", "-o", "pid,pgid", "-p", num);
    out = RUN(&st, "/bin/ps", "-o", "pid,comm", "-p", num);
    CHECK(st == 0 && strncmp(out, "  PID COMMAND\n", 14) == 0 && strstr(out, " ps\n") != NULL,
          "ps -o pid,comm: [%s]", out);
    free(out);

    out = RUN(&st, "/bin/ps", "-ef");
    CHECK(st == 0 && strncmp(out, "UID", 3) == 0 && strstr(out, "ps -ef") != NULL,
          "ps -ef: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/ps", "-el");
    CHECK(st == 0 && strncmp(out, "F S", 3) == 0, "ps -el: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/ps", "-ej");
    CHECK(st == 0 && strncmp(out, "  PID  PGID   SID", 17) == 0, "ps -ej: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/ps", "aux");
    CHECK(st == 0 && strncmp(out, "USER", 4) == 0 && strstr(out, "\nroot") != NULL,
          "ps aux: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/ps", "-e", "-o", "pid,ppid,pgid,stat,time,args");
    CHECK(st == 0 && strncmp(out, "  PID  PPID  PGID STAT     TIME COMMAND", 39) == 0,
          "ps -o header: [%s]", out);
    free(out);
    EXPECT_OUT(NULL, 2, NULL, "/bin/ps", "-o", "bogus");
    EXPECT_OUT("  PID TTY          TIME CMD\n", 1, NULL, "/bin/ps", "-p", "30999");
    return prog_done("ps");
}
