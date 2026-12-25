/*
 * which - locate a command in PATH
 *
 *   which [-a] name...
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int executable(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

int main(int argc, char **argv)
{
    const char *path = getenv("PATH");
    int all = 0, ret = 0, i = 1;

    if (path == NULL || *path == '\0')
        path = "/bin:/usr/bin:/sbin:/usr/sbin";
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-a") == 0)
            all = 1;
        else if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else {
            fprintf(stderr, "Usage: which [-a] name...\n");
            return 2;
        }
    }
    if (i == argc) {
        fprintf(stderr, "Usage: which [-a] name...\n");
        return 2;
    }
    for (; i < argc; i++) {
        const char *name = argv[i];
        int found = 0;

        if (strchr(name, '/') != NULL) {
            if (executable(name)) {
                printf("%s\n", name);
                found = 1;
            }
        } else {
            const char *p = path;

            while (!(found && !all)) {
                const char *colon = strchr(p, ':');
                size_t dl = colon ? (size_t) (colon - p) : strlen(p);
                char *full = malloc(dl + strlen(name) + 3);

                if (full == NULL)
                    return 1;
                if (dl == 0)
                    sprintf(full, "./%s", name);
                else
                    sprintf(full, "%.*s/%s", (int) dl, p, name);
                if (executable(full)) {
                    printf("%s\n", full);
                    found = 1;
                }
                free(full);
                if (colon == NULL)
                    break;
                p = colon + 1;
            }
        }
        if (!found)
            ret = 1;
    }
    return ret;
}
