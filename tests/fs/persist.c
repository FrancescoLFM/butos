/*
 * Long names survive a reboot (make test boots twice): checks what the
 * previous boot left in fstest-persist of the root and of the FAT32 partition, if anything, then writes it again.
 */
#include "fsutil.h"

#define N   6

static char path[512], buf[512];

static const char *const names[N] = {
    "A long name that needs several LFN entries.txt",
    "MiXeD CaSe Name.Data",
    "abcdefgh.txt",
    "stdnoreturn.h",
    "caff\xc3\xa8.txt",
    "Directory With Long Name",
};

static void content(int i, char *out, size_t size)
{
    rt_snprintf(out, size, "persistent content of entry %d: %s", i, names[i]);
}

static void persist(const char *dir)
{
    struct stat st;
    char want[512];

    if (sc2(stat, dir, &st) == 0) {
        for (int i = 0; i < N; i++) {
            CHECK(dir_has(dir, names[i]));
            rt_snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
            if (i == N - 1) {
                CHECK_EQ(sc2(stat, path, &st), 0);
                CHECK_EQ(st.st_mode & S_IFMT, S_IFDIR);
                rt_snprintf(path, sizeof(path), "%s/%s/inner file name.txt", dir, names[i]);
            }
            content(i, want, sizeof(want));
            CHECK_EQ(read_file(path, buf, sizeof(buf)), strlen(want));
            CHECK(!strcmp(buf, want));
        }
        CHECK_EQ(for_each_entry(dir, NULL, NULL), N);
        rt_printf("persist-lfn: previous boot's files found\n");
    }
    fresh_dir(dir);
    for (int i = 0; i < N; i++) {
        rt_snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        if (i == N - 1) {
            CHECK_EQ(sc2(mkdir, path, 0755), 0);
            rt_snprintf(path, sizeof(path), "%s/%s/inner file name.txt", dir, names[i]);
        }
        content(i, want, sizeof(want));
        CHECK(write_file(path, want, strlen(want)) == (long) strlen(want));
    }
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    persist("/fstest-persist");
    persist("/fat/fstest-persist");
    sc1(sync, 0);
    return 0;
}
