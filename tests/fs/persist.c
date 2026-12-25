/*
 * Long names survive a reboot (make test boots twice): checks what the
 * previous boot left in /fstest-persist, if anything, then writes it again.
 */
#include "fsutil.h"

#define DIR "/fstest-persist"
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

int main(int argc, char **argv, char **envp)
{
    struct stat st;
    char want[512];

    (void) argc;
    (void) argv;
    (void) envp;

    if (sc2(stat, DIR, &st) == 0) {
        for (int i = 0; i < N; i++) {
            CHECK(dir_has(DIR, names[i]));
            rt_snprintf(path, sizeof(path), "%s/%s", DIR, names[i]);
            if (i == N - 1) {
                CHECK_EQ(sc2(stat, path, &st), 0);
                CHECK_EQ(st.st_mode & S_IFMT, S_IFDIR);
                rt_snprintf(path, sizeof(path), "%s/%s/inner file name.txt", DIR, names[i]);
            }
            content(i, want, sizeof(want));
            CHECK_EQ(read_file(path, buf, sizeof(buf)), strlen(want));
            CHECK(!strcmp(buf, want));
        }
        CHECK_EQ(for_each_entry(DIR, NULL, NULL), N);
        rt_printf("persist-lfn: previous boot's files found\n");
    }
    fresh_dir(DIR);
    for (int i = 0; i < N; i++) {
        rt_snprintf(path, sizeof(path), "%s/%s", DIR, names[i]);
        if (i == N - 1) {
            CHECK_EQ(sc2(mkdir, path, 0755), 0);
            rt_snprintf(path, sizeof(path), "%s/%s/inner file name.txt", DIR, names[i]);
        }
        content(i, want, sizeof(want));
        CHECK(write_file(path, want, strlen(want)) == (long) strlen(want));
    }
    sc1(sync, 0);
    return 0;
}
