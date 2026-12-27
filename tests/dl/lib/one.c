#include <stdio.h>
#include "dl.h"

extern int nobody(void) __attribute__((weak));

__thread int one_tls = 11;
__thread char one_big[100];
const fn_t one_table[2] = { two_value, one_calls };

int one_calls(void)
{
    return overridden() + two_value();
}

int one_tls_next(void)
{
    return ++one_tls;
}

fn_t one_points_to_two(void)
{
    return two_value;
}

int one_weak(void)
{
    return nobody != NULL;
}

static __attribute__((constructor)) void start(void)
{
    note('1');
}

static __attribute__((destructor)) void end(void)
{
    printf("end one\n");
}
