/* separate compilation: -c of several files, then link; make if present */
#include "tt.h"

#define OUT "sum=10 fact=3628800\nutil from name.c\n"

int main(void)
{
    BUILD("-c", "data/util.c", "-o", "/tmp/util.o");
    BUILD("-c", "-DUTIL_ORIGIN=\"name.c\"", "data/name.c", "-o", "/tmp/name.o");
    BUILD("-c", "-Idata", "data/main.c", "-o", "/tmp/main.o");
    BUILD("-o", "/tmp/sep", "/tmp/main.o", "/tmp/util.o", "/tmp/name.o");
    RUN(OUT, 0, "/tmp/sep");

    /* sources and objects mixed in one command */
    BUILD("-o", "/tmp/sep2", "data/main.c", "/tmp/util.o", "-D", "UTIL_ORIGIN=\"name.c\"",
          "data/name.c");
    RUN(OUT, 0, "/tmp/sep2");

    /* an object compiled twice links with a duplicate symbol error */
    EXPECT_ERR("defined twice", 1, TCC, "-o", "/tmp/sep3", "/tmp/main.o", "/tmp/util.o",
               "/tmp/util.o", "/tmp/name.o");

    /* make, when installed */
    if (access("/usr/bin/make", X_OK) == 0) {
        prog_write_file("/tmp/mk.txt",
                        "CC = cc\n"
                        "CFLAGS = -I/test/tcc/data -DUTIL_ORIGIN='\"name.c\"'\n"
                        "/tmp/mkprog: /tmp/main.o /tmp/util.o /tmp/name.o\n"
                        "\t$(CC) -o $@ /tmp/main.o /tmp/util.o /tmp/name.o\n");
        RUN(NULL, 0, "/usr/bin/make", "-f", "/tmp/mk.txt");
        RUN(OUT, 0, "/tmp/mkprog");
        unlink("/tmp/mkprog");
        unlink("/tmp/mk.txt");
    } else {
        printf("sepcomp: no /usr/bin/make, make part skipped\n");
    }

    unlink("/tmp/sep");
    unlink("/tmp/sep2");
    unlink("/tmp/main.o");
    unlink("/tmp/util.o");
    unlink("/tmp/name.o");
    return prog_done("sepcomp");
}
