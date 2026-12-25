/* separate compilation: main.c + util.c (and libutil.a) */
#include <stdio.h>
#include "util.h"

int main(void)
{
    printf("sum=%d fact=%ld\n", util_sum(4), util_fact(10));
    printf("%s\n", util_name());
    return 0;
}
