/* Uses libone.so.1, that has to be found */
#include <stdio.h>
#include "dl.h"

int main(int argc, char **argv)
{
    printf("hello %d %d %s\n", one_calls(), argc, argc > 1 ? argv[1] : "-");
    return 0;
}
