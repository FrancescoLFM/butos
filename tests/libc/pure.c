/* The pure libc cases of `make -C userland/libc hosttest`, run on butos */

#include <stdio.h>
#include <unistd.h>
#include "cases.h"

int main(void)
{
    const char *tmp = access("/tmp", W_OK) == 0 ? "/tmp" : ".";

    cases_run(tmp);
    printf("pure: %d checks, %d failed\n", cases_checked, cases_failed);
    return cases_failed != 0;
}
