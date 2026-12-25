/* pwd [-L|-P]: print the working directory */

#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

/* $PWD is usable for -L when absolute, without . or .. components, and
   naming the current directory */
static int pwd_valid(const char *pwd)
{
    struct stat a, b;
    const char *p;

    if (pwd == NULL || pwd[0] != '/')
        return 0;
    for (p = pwd; *p; p++) {
        if (*p == '/' && p[1] == '.' && (p[2] == '/' || p[2] == '\0' ||
            (p[2] == '.' && (p[3] == '/' || p[3] == '\0'))))
            return 0;
    }
    return stat(pwd, &a) == 0 && stat(".", &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

int main(int argc, char *argv[])
{
    char buf[PATH_MAX];
    int logical = 1, c;

    while ((c = getopt(argc, argv, "LP")) != -1) {
        if (c == 'L')
            logical = 1;
        else if (c == 'P')
            logical = 0;
        else
            cu_usage(1, "pwd [-L|-P]");
    }
    if (optind < argc)
        cu_usage(1, "pwd [-L|-P]");
    if (logical && pwd_valid(getenv("PWD"))) {
        puts(getenv("PWD"));
        return 0;
    }
    if (getcwd(buf, sizeof buf) == NULL)
        err(1, "getcwd");
    puts(buf);
    return cu_finish(0);
}
