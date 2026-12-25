/* tty [-s]: print the name of the terminal on standard input
   (exit 1 and "not a tty" when it isn't one; -s prints nothing) */

#include <stdio.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int c, silent = 0;
    const char *name;

    while ((c = getopt(argc, argv, "s")) != -1) {
        if (c == 's')
            silent = 1;
        else
            cu_usage(2, "tty [-s]");
    }
    if (optind < argc)
        cu_usage(2, "tty [-s]");
    name = isatty(STDIN_FILENO) ? ttyname(STDIN_FILENO) : NULL;
    if (!silent)
        puts(name ? name : "not a tty");
    if (cu_finish(0) != 0)
        return 2;
    return name ? 0 : 1;
}
