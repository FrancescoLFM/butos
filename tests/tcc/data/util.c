#include "util.h"

int util_sum(int n)
{
    return n <= 0 ? 0 : n + util_sum(n - 1);
}

long util_fact(int n)
{
    return n <= 1 ? 1 : n * util_fact(n - 1);
}
