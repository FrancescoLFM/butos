/* Linked as a program that can go anywhere, as a static one, and with an interpreter that isn't there */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

static __thread int local = 5;
static int data = 3, *pointer = &data;
static char zeros[10000];

int main(int argc, char **argv)
{
    char *p = malloc(100000);

    for (size_t i = 0; i < sizeof zeros; i++)
        if (zeros[i])
            return 1;
    printf("%d %d %d %s %s\n", local, *pointer, p != NULL, argc > 1 ? argv[1] : "-",
           dlopen("/test/dl/lib/plugdep.so", RTLD_NOW) ? "loaded" : dlerror() ? "error" : "nothing");
    return 0;
}
