/* Where libraries are looked for, the dynamic linker run by hand, programs with more privileges */
#include <sys/mman.h>
#include <sys/mount.h>
#include "prog.h"
#include "auth.h"

#define BIN "/test/dl/bin/"
#define LIB "/test/dl/lib"
#define LD  "/lib/ld-butos.so.1"

static int output(const char *cmd, const char *want)
{
    char buf[512];
    size_t n;
    FILE *p = popen(cmd, "r");

    CHECK(p != NULL);
    n = fread(buf, 1, sizeof buf - 1, p);
    buf[n] = '\0';
    pclose(p);
    if (!strcmp(buf, want))
        return 1;
    printf("%s: [%s]\n", cmd, buf);
    return 0;
}

int main(void)
{
    struct prog_result r;
    int fd;

    /* Not found */
    unsetenv("LD_LIBRARY_PATH");
    CHECK(prog_run((char *[]) { BIN "hello", NULL }, NULL, &r) == 0);
    CHECK(r.status == 127 && strstr(r.err, "libone.so.1") && !*r.out);
    prog_free(&r);

    setenv("LD_LIBRARY_PATH", "/nowhere:" LIB, 1);
    EXPECT_OUT("hello 4 2 x\nend one\nend two\n", 0, NULL, BIN "hello", "x");
    CHECK(output(BIN "where", LIB "/libone.so.1 set\nend one\nend two\n"));
    CHECK(prog_run((char *[]) { BIN "lost", NULL }, NULL, &r) == 0);
    CHECK(r.status == 127 && strstr(r.err, "libgone.so.1") && !*r.out);
    prog_free(&r);

    CHECK(output("LD_PRELOAD=" LIB "/plugpre.so " BIN "hello", "hello 1004 1 -\nend one\nend two\n"));
    CHECK(output("LD_PRELOAD=/none.so " BIN "hello 2>/dev/null", "hello 4 1 -\nend one\nend two\n"));

    /* By hand */
    unsetenv("LD_LIBRARY_PATH");
    EXPECT_OUT("hello 4 2 y\nend one\nend two\n", 0, NULL, LD, "--library-path", LIB, BIN "hello", "y");
    EXPECT_OUT("5 3 1 z error\n", 0, NULL, LD, BIN "pie", "z");
    EXPECT_OUT(NULL, 2, NULL, LD);
    EXPECT_OUT(NULL, 127, NULL, LD, "/none");
    EXPECT_OUT(NULL, 127, NULL, LD, "/etc/passwd");
    CHECK(prog_run((char *[]) { "/usr/bin/ldd", "/bin/ls", NULL }, NULL, &r) == 0);
    CHECK(r.status == 0 && strstr(r.out, "libc.so.1 => /lib/libc.so.1"));
    prog_free(&r);
    EXPECT_OUT("\tstatically linked\n", 0, NULL, "/usr/bin/ldd", "/bin/sh");

    /* Other kinds of program */
    EXPECT_OUT("5 3 1 a error\n", 0, NULL, BIN "pie", "a");
    EXPECT_OUT("5 3 1 b error\n", 0, NULL, BIN "static", "b");
    CHECK(prog_run((char *[]) { BIN "nointerp", NULL }, NULL, &r) == 0);
    CHECK(r.status == 127 && strstr(r.err, "No such file"));
    prog_free(&r);

    /* (/tmp is mounted nosuid.) Whoever starts a set-user-ID program doesn't choose its libraries */
    CHECK(sh("mkdir -p /usr/local/lib") == 0);
    copy_program(BIN "where", "/usr/local/dlwhere", 04755, 0, 0);
    copy_program(BIN "where", "/usr/local/dlplain", 0755, 0, 0);
    setenv("LD_LIBRARY_PATH", LIB, 1);
    AS(1234, 1234, {
        CHECK(output("/usr/local/dlplain", LIB "/libone.so.1 set\nend one\nend two\n"));
        CHECK(output("/usr/local/dlwhere 2>/dev/null", ""));
    });
    CHECK(sh("cp " LIB "/libone.so.1 " LIB "/libtwo.so.1 /usr/local/lib/") == 0);
    AS(1234, 1234, {
        setenv("LD_PRELOAD", LIB "/plugpre.so", 1);
        CHECK(output("/usr/local/dlwhere", "/usr/local/lib/libone.so.1 unset\nend one\nend two\n"));
    });
    CHECK(unlink("/usr/local/lib/libone.so.1") == 0 && unlink("/usr/local/lib/libtwo.so.1") == 0);

    /* A program can't be written while it runs, a library can't be written by who can only read it */
    fd = open("/test/dl/search", O_WRONLY);
    CHECK(fd < 0 && errno == ETXTBSY);
    CHECK(truncate("/test/dl/search", 0) < 0 && errno == ETXTBSY);
    CHECK(unlink("/usr/local/dlwhere") == 0 && unlink("/usr/local/dlplain") == 0);
    CHECK(unlink("/tmp/none") < 0);
    return prog_done("search");
}
