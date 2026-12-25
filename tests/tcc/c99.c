/* C99 features: VLAs, designated initializers, compound literals, long
   long arithmetic, variadic macros and functions, inline, _Bool */
#include "tt.h"

#define OUT "arr 5 9 1 0\n" \
    "point 1 2 cl 10 20\n" \
    "union 3f800000\n" \
    "ll 370370367037035 -124999 643091 964506164158\n" \
    "ull 2635249153387078802 fffffffffffffff\n" \
    "i64 -9223372036854775808 9223372036854775808\n" \
    "vla 66 sizeof 48\n" \
    "bool 1 0\n" \
    "[log] sq=144\n" \
    "count 4 sum 10\n" \
    "func main\n" \
    "k0 k2 \n" \
    "double 123.457\n"

int main(void)
{
    BUILD("-std=c99", "-o", "/tmp/c99", "data/c99.c");
    RUN(OUT, 0, "/tmp/c99");
    /* the same through c99(1) */
    RUN("", 0, "/usr/bin/c99", "-o", "/tmp/c99", "data/c99.c");
    RUN(OUT, 0, "/tmp/c99");
    unlink("/tmp/c99");
    return prog_done("c99");
}
