/* static library: ar rcs, ar t, ar x, then -L -l */
#include "tt.h"

int main(void)
{
    BUILD("-c", "data/util.c", "-o", "/tmp/au.o");
    BUILD("-c", "-DUTIL_ORIGIN=\"libutil\"", "data/name.c", "-o", "/tmp/an.o");
    unlink("/tmp/libutil.a");
    RUN("", 0, "/usr/bin/ar", "rcs", "/tmp/libutil.a", "/tmp/au.o", "/tmp/an.o");
    RUN("au.o\nan.o\n", 0, "/usr/bin/ar", "t", "/tmp/libutil.a");
    RUN("au.o\nan.o\n", 0, TCC, "-ar", "t", "/tmp/libutil.a");
    RUN("", 0, "/usr/bin/ar", "-s", "/tmp/libutil.a");

    BUILD("-Idata", "-o", "/tmp/arl", "data/main.c", "-L/tmp", "-lutil");
    RUN("sum=10 fact=3628800\nutil from libutil\n", 0, "/tmp/arl");
    BUILD("-Idata", "-o", "/tmp/arl", "data/main.c", "-L", "/tmp", "-l", "util");
    RUN("sum=10 fact=3628800\nutil from libutil\n", 0, "/tmp/arl");
    /* the library file named directly */
    BUILD("-Idata", "-o", "/tmp/arl", "data/main.c", "/tmp/libutil.a");
    RUN("sum=10 fact=3628800\nutil from libutil\n", 0, "/tmp/arl");
    EXPECT_ERR("library 'nosuch' not found", 1, TCC, "-o", "/tmp/arl", "data/main.c", "-lnosuch");

    /* extract in /tmp */
    unlink("/tmp/au.o");
    unlink("/tmp/an.o");
    if (chdir("/tmp") == 0) {
        RUN("", 0, "/usr/bin/ar", "x", "libutil.a");
        chdir("/test/tcc");
    }
    prog_checks++;
    if (access("/tmp/au.o", R_OK) != 0 || access("/tmp/an.o", R_OK) != 0) {
        prog_failed++;
        printf("FAIL: ar x did not extract the members\n");
    }
    BUILD("-Idata", "-o", "/tmp/arl", "data/main.c", "/tmp/au.o", "/tmp/an.o");
    RUN("sum=10 fact=3628800\nutil from libutil\n", 0, "/tmp/arl");

    unlink("/tmp/arl");
    unlink("/tmp/au.o");
    unlink("/tmp/an.o");
    unlink("/tmp/libutil.a");
    return prog_done("arlib");
}
