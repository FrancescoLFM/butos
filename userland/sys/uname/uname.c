/*
 * uname - print system information
 *
 *   uname [-asnrvmpio]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>

enum { S = 1, N = 2, R = 4, V = 8, M = 16, P = 32, I = 64, O = 128 };

static void usage(void)
{
    fprintf(stderr, "Usage: uname [-asnrvmpio]\n"
                    "  -a  all of the following      -s  kernel name (default)\n"
                    "  -n  node name                 -r  kernel release\n"
                    "  -v  kernel version            -m  machine\n"
                    "  -p  processor                 -i  hardware platform\n"
                    "  -o  operating system\n");
    exit(2);
}

int main(int argc, char **argv)
{
    struct utsname u;
    unsigned fields = 0;
    int first = 1;
    const char *values[8];

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--all") == 0) {
            fields |= 0xFF;
            continue;
        }
        if (a[0] != '-' || a[1] == '\0')
            usage();
        for (a++; *a; a++)
            switch (*a) {
            case 'a': fields |= S | N | R | V | M | O; break;
            case 's': fields |= S; break;
            case 'n': fields |= N; break;
            case 'r': fields |= R; break;
            case 'v': fields |= V; break;
            case 'm': fields |= M; break;
            case 'p': fields |= P; break;
            case 'i': fields |= I; break;
            case 'o': fields |= O; break;
            default: usage();
            }
    }
    if (fields == 0)
        fields = S;
    if (uname(&u) < 0) {
        perror("uname");
        return 1;
    }
    values[0] = u.sysname;
    values[1] = u.nodename;
    values[2] = u.release;
    values[3] = u.version;
    values[4] = u.machine;
    values[5] = u.machine;          /* processor */
    values[6] = "pc";               /* hardware platform */
    values[7] = u.sysname;          /* operating system */
    for (int i = 0; i < 8; i++) {
        if (!(fields & (1u << i)))
            continue;
        printf("%s%s", first ? "" : " ", values[i]);
        first = 0;
    }
    putchar('\n');
    return 0;
}
