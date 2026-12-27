/*
 * cc: the system C compiler. Runs /usr/bin/tcc with the same arguments
 * (a tiny program: it was written when butos had no symbolic links).
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define TCC_PATH "/usr/bin/tcc"

int main(int argc, char **argv)
{
    (void) argc;
    argv[0] = "tcc";
    execv(TCC_PATH, argv);
    fprintf(stderr, "cc: %s: %s\n", TCC_PATH, strerror(errno));
    return 127;
}
