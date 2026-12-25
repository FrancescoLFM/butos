/* Test helper: prints its arguments as "[a] [b]" on one line; exits with
   the status given by $ARGS_STATUS (default 0) */
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    const char *st = getenv("ARGS_STATUS");

    for (int i = 1; i < argc; i++)
        printf("%s[%s]", i > 1 ? " " : "", argv[i]);
    putchar('\n');
    return st ? atoi(st) : 0;
}
