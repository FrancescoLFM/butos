/*
 * umount - unmount file systems
 *
 *   umount [-f] [-l] directory...
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>

int main(int argc, char **argv)
{
    int flags = 0, ret = 0, i;

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        for (const char *a = argv[i] + 1; *a; a++)
            switch (*a) {
            case 'f': flags |= 1; break;       /* MNT_FORCE */
            case 'l': flags |= 2; break;       /* MNT_DETACH */
            case 'v': case 'n': break;
            default:
                fprintf(stderr, "Usage: umount [-f] [-l] directory...\n");
                return 2;
            }
    }
    if (i == argc) {
        fprintf(stderr, "Usage: umount [-f] [-l] directory...\n");
        return 2;
    }
    for (; i < argc; i++) {
        int r = flags ? umount2(argv[i], flags) : umount(argv[i]);

        if (r < 0) {
            fprintf(stderr, "umount: %s: %s\n", argv[i], strerror(errno));
            ret = 1;
        }
    }
    return ret;
}
