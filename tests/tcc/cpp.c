/* preprocessor: -E -P, -D, -U, -I, predefined macros, -dM */
#include "tt.h"

int main(void)
{
    struct prog_result res;

    RUN("line: 7\n"
        "value: 42\n"
        "cat: foobar\n"
        "str: \"42\"\n"
        "va: \"%d %d\", 1, 2\n"
        "removed is not defined\n"
        "platform: butos\n"
        "c99 tinycc\n"
        "from header: \"defs.h included\"\n", 0,
        TCC, "-E", "-P", "-DVALUE=42", "-DREMOVED", "-UREMOVED", "-Idata/inc", "data/cpp.c");

    /* the predefined macros identify the platform */
    prog_checks++;
    if (prog_run((char *const[]){ TCC, "-dM", "-E", "data/hello.c", NULL }, NULL, &res) < 0) {
        prog_failed++;
    } else {
        if (strstr(res.out, "#define __butos__ 1") == NULL
            || strstr(res.out, "#define __unix__ 1") == NULL
            || strstr(res.out, "#define __i386__ 1") == NULL
            || strstr(res.out, "#define __ELF__ 1") == NULL
            || strstr(res.out, "__linux__") != NULL) {
            prog_failed++;
            printf("FAIL: predefined macros\n");
        }
        prog_free(&res);
    }

    /* a missing header is an error */
    EXPECT_ERR("include file 'defs.h' not found", 1, TCC, "-E", "data/cpp.c");
    return prog_done("cpp");
}
