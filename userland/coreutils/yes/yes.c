/* yes [string...]: print the arguments (or "y") forever */

#include <err.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    static char buf[8192];
    size_t len = 0, line;
    int i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc) {
        strcpy(buf, "y\n");
        len = 2;
    } else {
        for (; i < argc; i++) {
            size_t n = strlen(argv[i]);
            if (len + n + 2 > sizeof buf)
                errx(1, "arguments too long");
            memcpy(buf + len, argv[i], n);
            len += n;
            buf[len++] = i + 1 < argc ? ' ' : '\n';
        }
    }
    /* Fill the buffer with whole copies of the line */
    line = len;
    while (len + line <= sizeof buf) {
        memcpy(buf + len, buf, line);
        len += line;
    }
    for (;;)
        if (cu_write_all(STDOUT_FILENO, buf, len) < 0)
            err(1, "write error");
}
