/* logname: print the login name */

#include <err.h>
#include <stdio.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    const char *name;

    (void) argv;
    if (argc > 1)
        cu_usage(1, "logname");
    name = getlogin();
    if (name == NULL || *name == '\0')
        errx(1, "no login name");
    puts(name);
    return cu_finish(0);
}
