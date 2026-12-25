#include <stdio.h>

int main(int argc, char **argv)
{
    printf("hello, butos\n");
    for (int i = 1; i < argc; i++)
        printf("arg%d=%s\n", i, argv[i]);
    return argc > 1 ? argc - 1 : 0;
}
