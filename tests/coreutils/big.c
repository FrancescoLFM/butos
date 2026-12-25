/* 1 MiB file through cat, wc, head, tail, cp, cksum, md5sum on tmpfs and FAT */

#include "cut.h"

#define D "/tmp/cub"
#define F "/root/cub"
#define LINES 65536     /* 16 bytes each: 1 MiB */

static void line(char *buf, int i)
{
    snprintf(buf, 17, "line %06d abc\n", i);
}

int main(void)
{
    static char data[LINES * 16 + 1];
    char want[64], l[17], *s, *sum1, *sum2;
    int st;

    fixture_dir(D);
    remove_tree(F);
    mkdir(F, 0755);
    for (int i = 0; i < LINES; i++)
        line(data + i * 16, i);
    CHECK(write_bytes(D "/big", data, LINES * 16) == 0, "write the fixture");

    CHECK(REDIR(NULL, D "/out", B("cat"), D "/big") == 0 && same_files(D "/big", D "/out"), "cat 1 MiB");
    CHECK(REDIR(D "/big", D "/out", B("cat"), "-") == 0 && same_files(D "/big", D "/out"), "cat 1 MiB stdin");
    snprintf(want, sizeof want, "%7d %7d %7d " D "/big\n", LINES, LINES * 3, LINES * 16);
    s = RUN(&st, NULL, B("wc"), D "/big");
    CHECK(st == 0 && s && strcmp(s, want) == 0, "wc 1 MiB: [%s] want [%s]", s, want);
    free(s);
    OUT("line 000000 abc\nline 000001 abc\n", 0, NULL, B("head"), "-n", "2", D "/big");
    line(l, LINES - 1);
    OUT(l, 0, NULL, B("tail"), "-n", "1", D "/big");
    OUT(l, 0, NULL, B("tail"), "-c", "16", D "/big");
    CHECK(REDIR(D "/big", D "/out", B("tail"), "-n", "1") == 0 && file_is(D "/out", l), "tail of a 1 MiB pipe");
    CHECK(REDIR(NULL, D "/out", B("head"), "-c", "1048576", D "/big") == 0 && same_files(D "/big", D "/out"),
          "head -c everything");
    CHECK(REDIR(NULL, D "/out", B("tail"), "-n", "+1", D "/big") == 0 && same_files(D "/big", D "/out"),
          "tail -n +1 everything");

    OUT("", 0, NULL, B("cp"), D "/big", D "/copy");
    CHECK(same_files(D "/big", D "/copy"), "cp 1 MiB on tmpfs");
    OUT("", 0, NULL, B("cp"), D "/big", F "/copy");
    CHECK(same_files(D "/big", F "/copy"), "cp 1 MiB to FAT");
    OUT("", 0, NULL, B("cp"), F "/copy", D "/back");
    CHECK(same_files(D "/big", D "/back"), "cp 1 MiB from FAT");
    sum1 = RUN(&st, NULL, B("cksum"), D "/big");
    sum2 = RUN(&st, NULL, B("cksum"), F "/copy");
    CHECK(sum1 && sum2 && strncmp(sum1, sum2, strcspn(sum1, "/")) == 0 && strstr(sum1, " 1048576 "),
          "cksum: [%s] [%s]", sum1, sum2);
    free(sum1);
    free(sum2);
    sum1 = RUN(&st, NULL, B("md5sum"), D "/big");
    sum2 = RUN(&st, NULL, B("md5sum"), F "/copy");
    CHECK(sum1 && sum2 && strncmp(sum1, sum2, 32) == 0, "md5sum: [%s] [%s]", sum1, sum2);
    free(sum1);
    free(sum2);
    OUT("", 0, NULL, B("mv"), F "/copy", D "/moved");
    CHECK(!exists(F "/copy") && same_files(D "/big", D "/moved"), "mv 1 MiB across file systems");

    remove_tree(D);
    remove_tree(F);
    return prog_done("big");
}
