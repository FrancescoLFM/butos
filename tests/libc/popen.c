/* popen/pclose and system(): need /bin/sh, skipped without it */

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include "t.h"

int main(void)
{
    FILE *f;
    char buf[128], path[64];
    int st;

    if (access("/bin/sh", X_OK) != 0) {
        printf("popen: /bin/sh missing, skipped\n");
        return 0;
    }
    CHECK(system(NULL) != 0, "system(NULL) sees a shell");
    f = popen("echo hello", "r");
    CHECK(f && fgets(buf, sizeof buf, f) && !strcmp(buf, "hello\n"), "popen r");
    CHECK(f && pclose(f) == 0, "pclose status");
    st = system("exit 3");
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 3, "system exit status %#x", st);

    snprintf(path, sizeof path, "%s/p%d", access("/tmp", W_OK) == 0 ? "/tmp" : ".", (int) getpid() % 100000);
    snprintf(buf, sizeof buf, "cat > %s", path);
    f = popen(buf, "w");
    CHECK(f != NULL, "popen w");
    if (f) {
        fputs("written by popen\n", f);
        CHECK(pclose(f) == 0, "pclose w");
        f = fopen(path, "r");
        CHECK(f && fgets(buf, sizeof buf, f) && !strcmp(buf, "written by popen\n"), "popen w output");
        if (f)
            fclose(f);
        unlink(path);
    }
    return t_done("popen");
}
