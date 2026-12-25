/* sync - write cached file system data to disk */
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    (void) argv;
    if (argc > 1) {
        fprintf(stderr, "Usage: sync\n");
        return 2;
    }
    sync();
    return 0;
}
