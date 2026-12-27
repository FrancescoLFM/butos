#include <stdio.h>
#include <string.h>
#include "dl.h"

char order[32];
int two_shared = 2;
__thread int two_tls = 22;

void note(char c)
{
    order[strlen(order)] = c;
}

int two_value(void)
{
    return two_shared;
}

int *two_tls_addr(void)
{
    return &two_tls;
}

int overridden(void)
{
    return 2;
}

static __attribute__((constructor)) void start(void)
{
    note('2');
}

/* The last to go: after those who need it */
static __attribute__((destructor)) void end(void)
{
    printf("end two\n");
}
