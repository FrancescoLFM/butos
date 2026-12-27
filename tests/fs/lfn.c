/* Long file names on FAT32 (and the same names on tmpfs): case, length, aliases, UTF-8 */
#include "fsutil.h"

static char path[1200], name[300];

static void make(const char *dir, const char *n)
{
    rt_snprintf(path, sizeof(path), "%s/%s", dir, n);
    CHECK(write_file(path, n, strlen(n)) == (long) strlen(n));
}

static void check_content(const char *dir, const char *lookup, const char *expect)
{
    static char buf[400];

    rt_snprintf(path, sizeof(path), "%s/%s", dir, lookup);
    CHECK_EQ(read_file(path, buf, sizeof(buf)), strlen(expect));
    CHECK(!strcmp(buf, expect));
}

static void names_on(const char *dir, int fat)
{
    fresh_dir(dir);

    /* Exactly 8 characters before the extension (used to hang the kernel) */
    make(dir, "abcdefgh.txt");
    make(dir, "stdio_30.txt");
    make(dir, "ABCDEFGH.TXT2");
    CHECK(dir_has(dir, "abcdefgh.txt"));
    CHECK(dir_has(dir, "stdio_30.txt"));
    check_content(dir, "abcdefgh.txt", "abcdefgh.txt");

    /* Mixed case is preserved; FAT looks names up ignoring case */
    make(dir, "MixedCase.Name");
    make(dir, "lower.c");
    make(dir, "UPPER.H");
    CHECK(dir_has(dir, "MixedCase.Name"));
    CHECK(dir_has(dir, "lower.c"));
    CHECK(dir_has(dir, "UPPER.H"));
    if (fat) {
        check_content(dir, "mixedcase.name", "MixedCase.Name");
        check_content(dir, "LOWER.C", "lower.c");
        /* Creating it again under another case opens the same file */
        rt_snprintf(path, sizeof(path), "%s/MIXEDCASE.NAME", dir);
        CHECK_EQ(sc3(open, path, O_CREAT | O_EXCL | O_WRONLY, 0644), -EEXIST);
    } else {
        rt_snprintf(path, sizeof(path), "%s/mixedcase.name", dir);
        CHECK_EQ(file_size(path), -ENOENT);
    }

    /* Names that are not 8.3: spaces, several dots, leading dot, long extension */
    make(dir, "with some spaces.txt");
    make(dir, "many.dots.in.name.tar.gz");
    make(dir, ".hidden");
    make(dir, "stdnoreturn.h");
    make(dir, "Makefile.inc");
    CHECK(dir_has(dir, "with some spaces.txt"));
    CHECK(dir_has(dir, "many.dots.in.name.tar.gz"));
    CHECK(dir_has(dir, ".hidden"));
    CHECK(dir_has(dir, "stdnoreturn.h"));
    CHECK(dir_has(dir, "Makefile.inc"));
    check_content(dir, "Makefile.inc", "Makefile.inc");

    /* Many names with the same 8.3 basis need distinct ~N aliases */
    for (int i = 0; i < 12; i++) {
        rt_snprintf(name, sizeof(name), "Long File Name Number %d.text", i);
        make(dir, name);
    }
    for (int i = 0; i < 12; i++) {
        rt_snprintf(name, sizeof(name), "Long File Name Number %d.text", i);
        CHECK(dir_has(dir, name));
        check_content(dir, name, name);
    }

    /* Over 100 characters, and exactly 255 */
    for (int i = 0; i < 150; i++)
        name[i] = (char) ('a' + i % 26);
    rt_snprintf(name + 150, 20, ".data");
    make(dir, name);
    CHECK(dir_has(dir, name));
    check_content(dir, name, name);
    for (int i = 0; i < 255; i++)
        name[i] = (char) ('A' + i % 26);
    name[255] = '\0';
    make(dir, name);
    CHECK(dir_has(dir, name));
    rt_snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK_EQ(file_size(path), 255);
    name[255] = 'x';
    name[256] = '\0';
    rt_snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK_EQ(sc3(open, path, O_CREAT | O_WRONLY, 0644), -ENAMETOOLONG);

    /* UTF-8 */
    make(dir, "caff\xc3\xa8 \xe2\x82\xac.txt");
    CHECK(dir_has(dir, "caff\xc3\xa8 \xe2\x82\xac.txt"));
    if (fat) {
        /* Case folding covers Latin-1 too */
        check_content(dir, "CAFF\xc3\x88 \xe2\x82\xac.TXT", "caff\xc3\xa8 \xe2\x82\xac.txt");
        /* Characters FAT can't store */
        rt_snprintf(path, sizeof(path), "%s/bad:name", dir);
        CHECK_EQ(sc3(open, path, O_CREAT | O_WRONLY, 0644), -EINVAL);
        rt_snprintf(path, sizeof(path), "%s/bad*name?", dir);
        CHECK_EQ(sc3(open, path, O_CREAT | O_WRONLY, 0644), -EINVAL);
    }

    /* Long-named directories nest */
    rt_snprintf(path, sizeof(path), "%s/A Directory With A Long Name", dir);
    CHECK_EQ(sc2(mkdir, path, 0755), 0);
    rt_snprintf(path, sizeof(path), "%s/A Directory With A Long Name/Another One Inside", dir);
    CHECK_EQ(sc2(mkdir, path, 0755), 0);
    rt_snprintf(path, sizeof(path), "%s/A Directory With A Long Name/Another One Inside", dir);
    make(path, "deep file.txt");
    rt_snprintf(path, sizeof(path), "%s/A Directory With A Long Name/Another One Inside/deep file.txt", dir);
    CHECK_EQ(file_size(path), 13);

    /* Removing a long-named file frees its slots: the name can be created again */
    rt_snprintf(path, sizeof(path), "%s/with some spaces.txt", dir);
    CHECK_EQ(sc1(unlink, path), 0);
    CHECK(!dir_has(dir, "with some spaces.txt"));
    make(dir, "with some spaces.txt");
    CHECK_EQ(dir_has(dir, "with some spaces.txt"), 1);

    rmtree(dir);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, FAT_SCRATCH, 0755);
    names_on(FAT_SCRATCH "/lfn", 1);
    sc2(mkdir, TMP_SCRATCH, 0755);
    names_on(TMP_SCRATCH "/lfn", 0);
    names_on(ROOT_SCRATCH "/lfn", 0);
    /* The case of the 8-char name directly in /tmp, as the libc tests do */
    CHECK(write_file("/tmp/abcdefgh.txt", "x", 1) == 1);
    CHECK_EQ(sc1(unlink, "/tmp/abcdefgh.txt"), 0);
    rt_printf("lfn: ok\n");
    return 0;
}
