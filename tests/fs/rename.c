/* rename(2) semantics on FAT32 and tmpfs */
#include "fsutil.h"

static char a[512], b[512], buf[64];

#define P(dst, fmt, ...) rt_snprintf(dst, sizeof(dst), fmt, __VA_ARGS__)

static void semantics(const char *d, int fat)
{
    struct stat st1, st2;

    fresh_dir(d);

    /* Plain move inside a directory */
    P(a, "%s/one", d);
    P(b, "%s/two", d);
    CHECK(write_file(a, "first", 5) == 5);
    CHECK_EQ(sc2(rename, a, b), 0);
    CHECK_EQ(file_size(a), -ENOENT);
    CHECK_EQ(read_file(b, buf, sizeof(buf)), 5);
    CHECK(!strcmp(buf, "first"));

    /* Onto an existing file: replaced atomically */
    CHECK(write_file(a, "second!", 7) == 7);
    CHECK_EQ(sc2(rename, a, b), 0);
    CHECK_EQ(read_file(b, buf, sizeof(buf)), 7);
    CHECK(!strcmp(buf, "second!"));
    CHECK_EQ(file_size(a), -ENOENT);

    /* Onto itself: nothing happens */
    CHECK_EQ(sc2(rename, b, b), 0);
    CHECK_EQ(file_size(b), 7);

    /* Case-only rename */
    P(a, "%s/Two", d);
    CHECK_EQ(sc2(rename, b, a), 0);
    CHECK(dir_has(d, "Two"));
    CHECK(!dir_has(d, "two"));
    CHECK_EQ(file_size(a), 7);
    if (!fat)
        CHECK_EQ(file_size(b), -ENOENT);

    /* Across directories, the file keeps its data */
    P(b, "%s/sub", d);
    CHECK_EQ(sc2(mkdir, b, 0755), 0);
    P(b, "%s/sub/moved with a long name", d);
    CHECK_EQ(sc2(rename, a, b), 0);
    CHECK_EQ(read_file(b, buf, sizeof(buf)), 7);

    /* Directories: into an empty one (replaced), not into a non-empty one */
    P(a, "%s/dir1", d);
    CHECK_EQ(sc2(mkdir, a, 0755), 0);
    P(a, "%s/dir1/inside", d);
    CHECK(write_file(a, "in", 2) == 2);
    P(a, "%s/empty", d);
    CHECK_EQ(sc2(mkdir, a, 0755), 0);
    P(a, "%s/dir1", d);
    P(b, "%s/empty", d);
    CHECK_EQ(sc2(rename, a, b), 0);
    P(b, "%s/empty/inside", d);
    CHECK_EQ(file_size(b), 2);
    P(a, "%s/dir1", d);
    CHECK_EQ(file_size(a), -ENOENT);
    P(a, "%s/empty", d);
    P(b, "%s/sub", d);
    CHECK_EQ(sc2(rename, a, b), -ENOTEMPTY);

    /* The moved directory's ".." follows it */
    P(a, "%s/empty", d);
    P(b, "%s/sub/nested", d);
    CHECK_EQ(sc2(rename, a, b), 0);
    P(a, "%s/sub/nested/..", d);
    P(b, "%s/sub", d);
    CHECK_EQ(sc2(stat, a, &st1), 0);
    CHECK_EQ(sc2(stat, b, &st2), 0);
    CHECK_EQ(st1.st_ino, st2.st_ino);
    P(a, "%s/sub/nested/../moved with a long name", d);
    CHECK_EQ(file_size(a), 7);

    /* File over directory and directory over file */
    P(a, "%s/sub/moved with a long name", d);
    P(b, "%s/sub/nested", d);
    CHECK_EQ(sc2(rename, a, b), -EISDIR);
    CHECK_EQ(sc2(rename, b, a), -ENOTDIR);

    /* A directory can't move inside itself */
    P(a, "%s/sub", d);
    P(b, "%s/sub/nested/sub", d);
    CHECK_EQ(sc2(rename, a, b), -EINVAL);

    /* Missing source */
    P(a, "%s/nothing", d);
    P(b, "%s/else", d);
    CHECK_EQ(sc2(rename, a, b), -ENOENT);

    /* "." and ".." can't be renamed */
    P(a, "%s/sub/.", d);
    CHECK_EQ(sc2(rename, a, b) < 0, 1);

    rmtree(d);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, FAT_SCRATCH, 0755);
    sc2(mkdir, TMP_SCRATCH, 0755);
    semantics(FAT_SCRATCH "/ren", 1);
    semantics(TMP_SCRATCH "/ren", 0);
    semantics(ROOT_SCRATCH "/ren", 0);

    /* Across filesystems: EXDEV */
    CHECK(write_file(FAT_SCRATCH "/xdev", "x", 1) == 1);
    CHECK_EQ(sc2(rename, FAT_SCRATCH "/xdev", "/tmp/xdev"), -EXDEV);
    CHECK_EQ(file_size(FAT_SCRATCH "/xdev"), 1);
    CHECK_EQ(sc1(unlink, FAT_SCRATCH "/xdev"), 0);
    CHECK_EQ(sc2(rename, "/proc/self", "/tmp/self"), -EXDEV);
    rt_printf("rename: ok\n");
    return 0;
}
