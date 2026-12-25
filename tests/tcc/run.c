/* tcc -run: arguments, stdin, exit status, atexit, source from stdin */
#include "tt.h"

int main(void)
{
    char *hello = read_file("data/hello.c");

    RUN("hello, butos\n", 0, TCC, "-run", "data/hello.c");
    RUN("hello, butos\narg1=one\narg2=two words\n", 2, TCC, "-run", "data/hello.c", "one",
        "two words");
    EXPECT_OUT("argc=3 [x] [y z]\nstdin total 6\natexit\n", 0, "1\n2\n3\n", TCC, "-run",
               "data/args.c", "x", "y z");
    EXPECT_OUT("argc=2 [fail]\nstdin total 0\natexit\n", 5, NULL, TCC, "-run", "data/args.c",
               "fail");
    /* options before -run, program from stdin */
    if (hello != NULL)
        EXPECT_OUT("hello, butos\narg1=a\n", 1, hello, TCC, "-DX=1", "-run", "-", "a");
    free(hello);
    /* libc and float formatting through tcc's own libc */
    RUN("-7 -1.25 0.1 2 3.5 1e+10 \n"
        "1.414214 2.718e+00 3.141592654\n"
        "0.5000 0.5000 1.4142\n"
        "-3.00 3 3\n"
        "0.333333 6.022141e+23\n"
        "float 3.375 long double 0.14286\n"
        "-003.142|42    |ff|str\n"
        "bytes 16\n"
        "strtod 2500 atoi -17\n", 0, TCC, "-run", "data/mathio.c");
    return prog_done("run");
}
