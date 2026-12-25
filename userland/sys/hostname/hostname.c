/*
 * hostname - show or set the system's host name
 *
 *   hostname [-s] [name]
 *   hostname -F file
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(void)
{
    fprintf(stderr, "Usage: hostname [-s] [name]\n"
                    "       hostname -F file\n");
    exit(2);
}

static int set_name(const char *name)
{
    if (sethostname(name, strlen(name)) < 0) {
        fprintf(stderr, "hostname: %s: %s\n", name, strerror(errno));
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    char name[256];
    int shortname = 0;
    int i;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--short") == 0) {
            shortname = 1;
        } else if (strcmp(argv[i], "-F") == 0 || strcmp(argv[i], "--file") == 0) {
            FILE *f;

            if (i + 1 >= argc)
                usage();
            f = fopen(argv[i + 1], "r");
            if (f == NULL) {
                fprintf(stderr, "hostname: %s: %s\n", argv[i + 1], strerror(errno));
                return 1;
            }
            while (fgets(name, sizeof(name), f) != NULL) {
                name[strcspn(name, "\r\n")] = '\0';
                if (name[0] != '\0' && name[0] != '#') {
                    fclose(f);
                    return set_name(name);
                }
            }
            fclose(f);
            fprintf(stderr, "hostname: %s: no host name\n", argv[i + 1]);
            return 1;
        } else {
            usage();
        }
    }
    if (i < argc) {
        if (i + 1 != argc)
            usage();
        return set_name(argv[i]);
    }
    if (gethostname(name, sizeof(name)) < 0) {
        perror("hostname");
        return 1;
    }
    name[sizeof(name) - 1] = '\0';
    if (shortname)
        name[strcspn(name, ".")] = '\0';
    printf("%s\n", name);
    return 0;
}
