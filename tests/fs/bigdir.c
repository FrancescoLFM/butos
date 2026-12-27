/* Large directories (300 files, the directory grows over many clusters) and deep nesting */
#include "fsutil.h"

#define NFILES  300
#define DEPTH   24

static char path[2048], buf[64];
static unsigned char seen[NFILES];

static void seen_fn(const char *dir, const char *name, unsigned char type, void *ctx)
{
    int n = 0;

    (void) dir;
    (void) ctx;
    CHECK_EQ(type, DT_REG);
    CHECK(!strncmp(name, "file number ", 12));
    for (const char *p = name + 12; *p >= '0' && *p <= '9'; p++)
        n = n * 10 + (*p - '0');
    CHECK(n >= 0 && n < NFILES);
    CHECK_EQ(seen[n], 0);
    seen[n] = 1;
}

static void big_dir(const char *dir)
{
    fresh_dir(dir);
    for (int i = 0; i < NFILES; i++) {
        rt_snprintf(path, sizeof(path), "%s/file number %d.txt", dir, i);
        rt_snprintf(buf, sizeof(buf), "%d", i);
        CHECK(write_file(path, buf, strlen(buf)) > 0);
    }
    memset(seen, 0, sizeof(seen));
    CHECK_EQ(for_each_entry(dir, seen_fn, NULL), NFILES);
    for (int i = 0; i < NFILES; i++)
        CHECK(seen[i]);
    /* Every file still has its own content */
    for (int i = 0; i < NFILES; i += 37) {
        rt_snprintf(path, sizeof(path), "%s/file number %d.txt", dir, i);
        rt_snprintf(buf + 32, 16, "%d", i);
        CHECK(read_file(path, buf, 32) > 0);
        CHECK(!strcmp(buf, buf + 32));
    }
    /* Remove the even ones, then the rest */
    for (int i = 0; i < NFILES; i += 2) {
        rt_snprintf(path, sizeof(path), "%s/file number %d.txt", dir, i);
        CHECK_EQ(sc1(unlink, path), 0);
    }
    CHECK_EQ(for_each_entry(dir, NULL, NULL), NFILES / 2);
    CHECK_EQ(sc1(rmdir, dir), -ENOTEMPTY);
    rmtree(dir);
    CHECK_EQ(file_size(dir), -ENOENT);
}

static void deep(const char *base)
{
    char cwd[2048];
    size_t len;

    fresh_dir(base);
    CHECK_EQ(sc1(chdir, base), 0);
    for (int i = 0; i < DEPTH; i++) {
        rt_snprintf(buf, sizeof(buf), "level %d directory", i);
        CHECK_EQ(sc2(mkdir, buf, 0755), 0);
        CHECK_EQ(sc1(chdir, buf), 0);
    }
    CHECK(write_file("bottom.txt", "deep", 4) == 4);
    CHECK(sc2(getcwd, cwd, sizeof(cwd)) > 0);
    len = strlen(base);
    CHECK(!strncmp(cwd, base, len));
    CHECK(strstr(cwd, "/level 23 directory") != NULL);
    /* The same file through the absolute path, and through ".." chains */
    rt_snprintf(path, sizeof(path), "%s/bottom.txt", cwd);
    CHECK_EQ(file_size(path), 4);
    CHECK_EQ(sc1(chdir, "../../.."), 0);
    CHECK_EQ(file_size("level 21 directory/level 22 directory/level 23 directory/bottom.txt"), 4);
    CHECK_EQ(sc1(chdir, "/"), 0);
    rmtree(base);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, FAT_SCRATCH, 0755);
    sc2(mkdir, TMP_SCRATCH, 0755);
    big_dir(FAT_SCRATCH "/big");
    big_dir(TMP_SCRATCH "/big");
    big_dir(ROOT_SCRATCH "/big");
    deep(FAT_SCRATCH "/deep");
    deep(TMP_SCRATCH "/deep");
    deep(ROOT_SCRATCH "/deep");
    rt_printf("bigdir: ok\n");
    return 0;
}
