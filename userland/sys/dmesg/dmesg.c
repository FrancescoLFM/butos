/*
 * dmesg - print or clear the kernel message buffer
 *
 *   dmesg [-c | -C] [-s size]
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/butos.h>

#define LOG_MAX (256 * 1024)

static void usage(void)
{
    fprintf(stderr, "Usage: dmesg [-c | -C] [-s size]\n"
                    "  -c  print the buffer, then clear it\n"
                    "  -C  clear the buffer without printing\n"
                    "  -s  buffer size to read\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int clear = 0, print = 1;
    size_t size = LOG_MAX;
    char *buf;
    int n;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--read-clear") == 0) {
            clear = 1;
        } else if (strcmp(argv[i], "-C") == 0 || strcmp(argv[i], "--clear") == 0) {
            clear = 1;
            print = 0;
        } else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            size = (size_t) strtoul(argv[++i], NULL, 10);
            if (size == 0)
                usage();
        } else {
            usage();
        }
    }
    buf = malloc(size + 1);
    if (buf == NULL) {
        perror("dmesg");
        return 1;
    }
    n = klogctl_read(buf, print ? size : 0, clear);
    if (n < 0) {
        fprintf(stderr, "dmesg: read kernel buffer failed: %s\n", strerror(errno));
        return 1;
    }
    if (print && n > 0) {
        fwrite(buf, 1, (size_t) n, stdout);
        if (buf[n - 1] != '\n')
            putchar('\n');
    }
    free(buf);
    return fflush(stdout) == 0 ? 0 : 1;
}
