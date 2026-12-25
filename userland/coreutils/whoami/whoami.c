/* whoami: print the effective user name */

#include <stdio.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    (void) argv;
    if (argc > 1)
        cu_usage(1, "whoami");
    puts(cu_user_name(geteuid()));
    return cu_finish(0);
}
