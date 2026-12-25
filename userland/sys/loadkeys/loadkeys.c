/*
 * loadkeys - select the console keyboard layout
 *
 *   loadkeys [-q] [layout]     without a layout, print the current one
 *   loadkeys -l                list the layouts built into the kernel
 *
 * Uses the KDSETKEYMAP/KDGETKEYMAP/KDLISTKEYMAP ioctls on /dev/console.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <butos/ioctl.h>

static void usage(void)
{
    fprintf(stderr, "Usage: loadkeys [-q] [layout]\n"
                    "       loadkeys -l\n"
                    "  -q  don't print the selected layout\n"
                    "  -l  list the available layouts\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *name = NULL;
    int quiet = 0, list = 0, fd;
    char cur[16], all[256];

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-q") == 0 || strcmp(argv[i], "--quiet") == 0)
            quiet = 1;
        else if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "--list") == 0)
            list = 1;
        else if (argv[i][0] != '-' && name == NULL)
            name = argv[i];
        else
            usage();
    }
    fd = open("/dev/console", O_RDONLY);
    if (fd < 0)
        fd = 0;
    if (list) {
        memset(all, 0, sizeof(all));
        if (ioctl(fd, KDLISTKEYMAP, all) < 0) {
            fprintf(stderr, "loadkeys: can't list the layouts: %s\n", strerror(errno));
            return 1;
        }
        for (char *p = all; *p; p++)
            if (*p == ' ')
                *p = '\n';
        printf("%s\n", all);
        return 0;
    }
    if (name != NULL) {
        size_t n = strlen(name);

        /* accept file-like names: us.map, it.kmap */
        char layout[16];

        if (n >= sizeof(layout))
            n = sizeof(layout) - 1;
        memcpy(layout, name, n);
        layout[n] = '\0';
        layout[strcspn(layout, ".")] = '\0';
        if (ioctl(fd, KDSETKEYMAP, layout) < 0) {
            if (errno == EINVAL || errno == ENOENT) {
                memset(all, 0, sizeof(all));
                ioctl(fd, KDLISTKEYMAP, all);
                fprintf(stderr, "loadkeys: %s: unknown layout (%s)\n", name, all[0] ? all : "?");
            } else {
                fprintf(stderr, "loadkeys: %s: %s\n", name, strerror(errno));
            }
            return 1;
        }
        if (quiet)
            return 0;
    }
    memset(cur, 0, sizeof(cur));
    if (ioctl(fd, KDGETKEYMAP, cur) < 0) {
        fprintf(stderr, "loadkeys: can't read the layout: %s\n", strerror(errno));
        return 1;
    }
    cur[sizeof(cur) - 1] = '\0';
    printf("%s\n", cur);
    return 0;
}
