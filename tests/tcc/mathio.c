/* a program using stdio, malloc and math, linked with -lm */
#include "tt.h"

int main(void)
{
    BUILD("-o", "/tmp/mathio", "data/mathio.c", "-lm");
    RUN("-7 -1.25 0.1 2 3.5 1e+10 \n"
        "1.414214 2.718e+00 3.141592654\n"
        "0.5000 0.5000 1.4142\n"
        "-3.00 3 3\n"
        "0.333333 6.022141e+23\n"
        "float 3.375 long double 0.14286\n"
        "-003.142|42    |ff|str\n"
        "bytes 16\n"
        "strtod 2500 atoi -17\n", 0, "/tmp/mathio");
    unlink("/tmp/mathio");
    return prog_done("mathio");
}
