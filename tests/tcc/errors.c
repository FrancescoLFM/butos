/* error reporting: syntax errors, undefined symbols, missing files */
#include "tt.h"

int main(void)
{
    unlink("/tmp/bad");
    EXPECT_ERR("data/bad.c:6: error:", 1, TCC, "-o", "/tmp/bad", "data/bad.c");
    prog_checks++;
    if (access("/tmp/bad", F_OK) == 0) {
        prog_failed++;
        printf("FAIL: output written despite the error\n");
    }
    EXPECT_ERR("error:", 1, TCC, "-c", "data/bad.c", "-o", "/tmp/bad.o");
    EXPECT_ERR("error:", 1, TCC, "-run", "data/bad.c");

    prog_write_file("/tmp/undef.c", "int nosuchfn(void);\nint main(void) { return nosuchfn(); }\n");
    EXPECT_ERR("reference to 'nosuchfn'", 1, TCC, "-o", "/tmp/undef", "/tmp/undef.c");
    EXPECT_ERR("nosuchfn", 1, TCC, "-run", "/tmp/undef.c");
    EXPECT_ERR("file 'data/none.c' not found", 1, TCC, "-c", "data/none.c");
    /* warnings do not fail the build, -Werror does */
    prog_write_file("/tmp/warn.c", "int main(void) { char *p = 1; return p != 0 ? 0 : 1; }\n");
    EXPECT_ERR("warning:", 0, TCC, "-o", "/tmp/warn", "/tmp/warn.c");
    EXPECT_ERR("error:", 1, TCC, "-Werror", "-o", "/tmp/warn", "/tmp/warn.c");
    RUN("", 0, "/tmp/warn");

    unlink("/tmp/undef.c");
    unlink("/tmp/warn.c");
    unlink("/tmp/warn");
    unlink("/tmp/bad.o");
    return prog_done("errors");
}
