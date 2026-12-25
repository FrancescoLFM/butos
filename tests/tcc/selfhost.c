/*
 * Self-hosting: the installed tcc compiles tcc's own sources (data/self:
 * the patched vendored tree, config.h and the libc symbol table, made by
 * ports/tinycc "make selfsrc") into /tmp/tcc2; tcc2 compiles and runs
 * hello.c, then compiles tcc again into /tmp/tcc3, which must be identical
 * to tcc2 (fixed point).
 */
#include "tt.h"

static int same_file(const char *a, const char *b)
{
    int fa = open(a, O_RDONLY), fb = open(b, O_RDONLY), same = fa >= 0 && fb >= 0;
    char ba[4096], bb[4096];
    ssize_t na, nb;

    while (same) {
        na = read(fa, ba, sizeof(ba));
        nb = read(fb, bb, sizeof(bb));
        if (na != nb || na < 0 || memcmp(ba, bb, (size_t) na) != 0)
            same = 0;
        if (na <= 0)
            break;
    }
    if (fa >= 0)
        close(fa);
    if (fb >= 0)
        close(fb);
    return same;
}

int main(void)
{
    BUILD("-DONE_SOURCE=1", "-o", "/tmp/tcc2", "data/self/tcc.c", "data/self/rtsyms.c");
    RUN("", 0, "/tmp/tcc2", "-o", "/tmp/hello5", "data/hello.c");
    RUN("hello, butos\n", 0, "/tmp/hello5");
    RUN("hello, butos\narg1=z\n", 1, "/tmp/tcc2", "-run", "data/hello.c", "z");

    RUN("", 0, "/tmp/tcc2", "-DONE_SOURCE=1", "-o", "/tmp/tcc3", "data/self/tcc.c",
        "data/self/rtsyms.c");
    prog_checks++;
    if (!same_file("/tmp/tcc2", "/tmp/tcc3")) {
        prog_failed++;
        printf("FAIL: tcc2 and tcc3 differ\n");
    }

    unlink("/tmp/tcc2");
    unlink("/tmp/tcc3");
    unlink("/tmp/hello5");
    return prog_done("selfhost");
}
