/* The code of programs and libraries is in memory only once */
#include <sys/wait.h>
#include "auth.h"
#include "dl.h"

#define N 20

static long free_kb(void)
{
    char line[128];
    long kb = -1;
    FILE *f = fopen("/proc/meminfo", "r");

    CHECK(f != NULL);
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "MemFree: %ld", &kb) == 1)
            break;
    fclose(f);
    return kb;
}

int main(void)
{
    pid_t pid[N];
    long before, each;
    int st;

    /* In the cache once */
    CHECK(sh("/usr/bin/awk 'BEGIN { exit 0 }'") == 0);
    before = free_kb();
    for (int i = 0; i < N; i++) {
        pid[i] = fork();
        if (pid[i] == 0) {
            execl("/bin/sleep", "sleep", "100", (char *) NULL);
            _exit(1);
        }
    }
    usleep(500000);
    each = (before - free_kb()) / N;
    for (int i = 0; i < N; i++)
        CHECK(kill(pid[i], SIGKILL) == 0 && waitpid(pid[i], &st, 0) == pid[i] && WTERMSIG(st) == SIGKILL);
    printf("%ld KB for each process\n", each);
    /* Kernel stack, page tables, stack, data of the libc: its 250 KB of code would be too much */
    CHECK(each > 0 && each < 120);
    return 0;
}
