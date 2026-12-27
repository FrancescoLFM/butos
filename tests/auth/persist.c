/* Owners and permission bits survive a reboot (the tests run twice) */

#include "auth.h"

static const char *const dirs[] = { "/authkeep", "/fat/authkeep" };

static const struct {
    const char *name;
    mode_t mode;
    uid_t uid;
    gid_t gid;
} files[] = {
    { "a", 0600, 1000, 1000 }, { "a file with a long name.txt", 06755, 0, 5 }, { "b", 0, 4094, 1 },
    { "c", 07777, 1, 4094 }, { "NoBody", 0440, 65534, 65534 }, { "d", 0222, 2048, 2047 },
    { "dir", 01770, 1234, 3210 }, { "Another Directory", 02750, 65534, 10 },
};

#define N (sizeof(files) / sizeof(files[0]))

static void check(const char *dir, const char *when)
{
    for (size_t i = 0; i < N; i++) {
        char path[128];
        struct stat st;

        snprintf(path, sizeof(path), "%s/%s", dir, files[i].name);
        if (stat(path, &st) < 0 || (st.st_mode & 07777) != files[i].mode || st.st_uid != files[i].uid ||
            st.st_gid != files[i].gid) {
            fprintf(stderr, "%s, %s: %o %d %d\n", path, when, st.st_mode, (int) st.st_uid, (int) st.st_gid);
            exit(1);
        }
        CHECK(!!S_ISDIR(st.st_mode) == (i >= 6));
    }
}

/* A directory found through "..": its entry has to be looked for in its parent */
static void from_inside(const char *dir)
{
    struct stat st;

    CHECK(chdir(dir) == 0 && chdir("dir/sub") == 0);
    CHECK(stat("..", &st) == 0 && (st.st_mode & 07777) == 01770 && st.st_uid == 1234 && st.st_gid == 3210);
    CHECK(chdir("../../Another Directory/sub") == 0);
    AS(1000, 1000, FAILS(open("..", O_RDONLY), EACCES); FAILS(stat("../sub", &st), EACCES););
    AS(1000, 10, CHECK(open("..", O_RDONLY) >= 0); FAILS(mkdir("../new", 0755), EACCES););
    CHECK(chdir("/") == 0);
}

static void persist(const char *dir)
{
    struct stat st;
    char cmd[64], dir2[64];

    snprintf(dir2, sizeof(dir2), "%s.2", dir);
    if (stat(dir, &st) == 0) {
        from_inside(dir);
        check(dir, "after the reboot");
        printf("persist: found what the previous boot left\n");
        snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
        CHECK(sh(cmd) == 0);
    }
    CHECK(mkdir(dir, 0755) == 0 && mkdir(dir2, 0755) == 0);
    for (size_t i = 0; i < N; i++) {
        char path[128], other[160];

        snprintf(path, sizeof(path), "%s/%s", dir, files[i].name);
        snprintf(other, sizeof(other), "%s/%s", dir2, files[i].name);
        if (i >= 6) {
            CHECK(mkdir(path, 0700) == 0);
            snprintf(other, sizeof(other), "%s/sub", path);
            CHECK(mkdir(other, 0755) == 0);
            CHECK(chown(path, files[i].uid, files[i].gid) == 0 && chmod(path, files[i].mode) == 0);
        } else {
            put_file(path, "x", files[i].mode, files[i].uid, files[i].gid);
            /* They follow the file */
            CHECK(rename(path, other) == 0 && rename(other, path) == 0);
        }
    }
    CHECK(rmdir(dir2) == 0);
    from_inside(dir);
    check(dir, "just written");
}

int main(void)
{
    persist(dirs[0]);
    persist(dirs[1]);
    sync();
    return 0;
}
