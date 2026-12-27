/* A library for dlopen, which uses one that is there already and one symbol of its own */
#include <stdlib.h>
#include "dl.h"

static __thread int counter = 100;
__thread char plug_big[5000];
int plug_data = 7;

int plug_next(void)
{
    plug_big[counter - 100]++;
    return ++counter;
}

int plug_big_used(void)
{
    int n = 0;

    for (int i = 0; i < 5000; i++)
        n += plug_big[i] != 0;
    return n;
}

int plug_two(void)
{
    return two_value() + plug_data;
}

int plug_only_here(void)
{
    return 77;
}

static __attribute__((constructor)) void start(void)
{
    note('p');
}
