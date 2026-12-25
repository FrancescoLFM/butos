/* stdio on real files: buffered writes/reads, seeking, append, tmpfile, data file */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "t.h"

static char path[128], path2[128];

static void big_file(void)
{
    FILE *f = fopen(path, "w");
    char line[64];
    int i, ok = 1;
    struct stat st;

    CHECK(f != NULL, "fopen w %s", path);
    if (!f)
        return;
    for (i = 0; i < 20000; i++)
        fprintf(f, "line %05d %s\n", i, i % 3 ? "abc" : "defgh");
    CHECK(fclose(f) == 0, "fclose");
    CHECK(stat(path, &st) == 0 && st.st_size == 20000 * 15 + (20000 + 2) / 3 * 2, "size %ld", (long) st.st_size);

    f = fopen(path, "r");
    CHECK(f != NULL, "fopen r");
    if (!f)
        return;
    for (i = 0; i < 20000; i++) {
        char want[64];
        snprintf(want, sizeof want, "line %05d %s\n", i, i % 3 ? "abc" : "defgh");
        if (!fgets(line, sizeof line, f) || strcmp(line, want)) {
            ok = 0;
            break;
        }
    }
    CHECK(ok, "read back line %d", i);
    CHECK(fgets(line, sizeof line, f) == NULL && feof(f), "EOF after last line");
    CHECK(fseek(f, 15 * 3 + 2, SEEK_SET) == 0 && fgets(line, sizeof line, f) && !strcmp(line, "line 00003 defgh\n"),
          "fseek into the file: %s", line);
    CHECK(fseek(f, -6, SEEK_END) == 0 && ftell(f) == st.st_size - 6, "ftell from end");
    CHECK(fclose(f) == 0, "fclose");
}

static void modes(void)
{
    FILE *f;
    char buf[64];
    int n;

    f = fopen(path2, "w+");
    CHECK(f && fputs("hello world", f) >= 0, "w+");
    if (!f)
        return;
    rewind(f);
    CHECK(fread(buf, 1, 5, f) == 5 && !memcmp(buf, "hello", 5), "read in w+");
    CHECK(fseek(f, 0, SEEK_CUR) == 0 && fputs("_", f) >= 0, "switch to write");
    rewind(f);
    CHECK(fgets(buf, sizeof buf, f) && !strcmp(buf, "hello_world"), "w+ result %s", buf);
    fclose(f);

    f = fopen(path2, "a+");
    CHECK(f && fputs("!", f) >= 0, "a+");
    if (f) {
        rewind(f);
        CHECK(fgets(buf, sizeof buf, f) && !strcmp(buf, "hello_world!"), "a+ result %s", buf);
        fclose(f);
    }
    f = fopen(path2, "r+");
    CHECK(f && fscanf(f, "%5s", buf) == 1 && !strcmp(buf, "hello"), "fscanf");
    if (f)
        fclose(f);
    CHECK(fopen(path2, "wx") == NULL && errno == EEXIST, "wx on existing file");
    CHECK(rename(path2, path) == 0 && access(path2, F_OK) != 0, "rename");
    f = fopen(path, "r");
    n = f ? (int) fread(buf, 1, sizeof buf, f) : -1;
    CHECK(n == 12, "renamed file size %d", n);
    if (f)
        fclose(f);
}

static void misc(void)
{
    FILE *f = tmpfile();
    char buf[32];
    int fd, p[2];

    CHECK(f != NULL, "tmpfile");
    if (f) {
        fprintf(f, "%d %s", 99, "tmp");
        rewind(f);
        CHECK(fgets(buf, sizeof buf, f) && !strcmp(buf, "99 tmp"), "tmpfile contents");
        fclose(f);
    }
    CHECK(pipe(p) == 0, "pipe");
    f = fdopen(p[1], "w");
    CHECK(f != NULL, "fdopen");
    if (f) {
        fputs("through a pipe\n", f);
        fclose(f);
        f = fdopen(p[0], "r");
        CHECK(f && fgets(buf, sizeof buf, f) && !strcmp(buf, "through a pipe\n"), "read pipe stream");
        if (f)
            fclose(f);
    }
    fd = open(path, O_RDONLY);
    CHECK(fd >= 0, "open");
    f = fd >= 0 ? fdopen(fd, "r") : NULL;
    CHECK(f && setvbuf(f, NULL, _IONBF, 0) == 0 && fgetc(f) == 'h', "unbuffered stream");
    if (f)
        fclose(f);
}

static void data_file(void)
{
    FILE *f = fopen("data/lines.txt", "r");
    char *line = NULL, word[16];
    size_t cap = 0;
    int n = 0, a;
    double d;
    ssize_t len;

    CHECK(f != NULL, "open data/lines.txt");
    if (!f)
        return;
    while ((len = getline(&line, &cap, f)) >= 0) {
        n++;
        if (n == 3)
            CHECK(sscanf(line, "third: %d %lf %15s", &a, &d, word) == 3 && a == 12 && d == 34.5 &&
                  !strcmp(word, "xyz"), "parse line 3");
        if (n == 4)
            CHECK(len == 1, "empty line");
    }
    CHECK(n == 5 && !strcmp(line, "last line after an empty one\n"), "lines %d", n);
    free(line);
    fclose(f);
}

int main(void)
{
    const char *dir = access("/tmp", W_OK) == 0 ? "/tmp" : ".";

    snprintf(path, sizeof path, "%s/s%d.txt", dir, (int) getpid() % 100000);
    snprintf(path2, sizeof path2, "%s/t%d.txt", dir, (int) getpid() % 100000);
    big_file();
    modes();
    misc();
    data_file();
    unlink(path);
    unlink(path2);
    return t_done("stdio");
}
