/* printenv [name...]: print the whole environment, or the values of the
   named variables (exit 1 if one is not set) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

extern char **environ;

int main(int argc, char *argv[])
{
    int status = 0, i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc) {
        for (char **e = environ; *e; e++)
            puts(*e);
        return cu_finish(0);
    }
    for (; i < argc; i++) {
        const char *v = strchr(argv[i], '=') ? NULL : getenv(argv[i]);
        if (v == NULL)
            status = 1;
        else
            puts(v);
    }
    return cu_finish(status);
}
