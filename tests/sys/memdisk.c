/* free, df, du, lsblk, mount/umount: sane output (skips missing interfaces) */
#include "systest.h"
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/mount.h>

static void test_free(void)
{
    int st;
    char *out = RUN(&st, "/bin/free");
    const char *mem = strstr(out, "\nMem:");
    unsigned long long total = 0, used = 0, fr = 0;

    CHECK(st == 0 && strstr(out, "total") != NULL, "free: [%s]", out);
    CHECK(mem != NULL && sscanf(mem + 5, "%llu %llu %llu", &total, &used, &fr) == 3 && total > 0 &&
          fr <= total, "free Mem line: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/free", "-m");
    CHECK(st == 0 && strstr(out, "Swap:") != NULL, "free -m: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/free", "-h", "-t");
    CHECK(st == 0 && strstr(out, "Total:") != NULL, "free -h -t: [%s]", out);
    free(out);
}

static void test_df(void)
{
    struct statvfs sv;
    int st;
    char *out;

    if (statvfs("/", &sv) < 0) {
        printf("SKIP: df: statvfs: %s\n", strerror(errno));
        return;
    }
    out = RUN(&st, "/bin/df");
    CHECK(st == 0 && strncmp(out, "Filesystem", 10) == 0 && strstr(out, " /\n") != NULL, "df: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/df", "-h", "-T", "/");
    CHECK(st == 0 && strstr(out, "Type") != NULL && strstr(out, " /\n") != NULL, "df -hT /: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/df", "-k", "/tmp");
    CHECK(st == 0 && strstr(out, "1K-blocks") != NULL, "df -k /tmp: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/df", "/nonexistent");
    CHECK(st == 1, "df /nonexistent status %d", st);
    free(out);
}

static void test_du(void)
{
    char buf[3000];
    int st;
    char *out;
    unsigned long kb = 0;
    int fd;

    mkdir("/tmp/dut", 0755);
    mkdir("/tmp/dut/sub", 0755);
    memset(buf, 'x', sizeof(buf));
    fd = open("/tmp/dut/f1", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    (void) !write(fd, buf, sizeof(buf));
    close(fd);
    fd = open("/tmp/dut/sub/f2", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    (void) !write(fd, buf, sizeof(buf));
    close(fd);
    out = RUN(&st, "/bin/du", "-s", "/tmp/dut");
    CHECK(st == 0 && sscanf(out, "%lu", &kb) == 1 && kb >= 6 && strstr(out, "\t/tmp/dut\n") != NULL,
          "du -s: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/du", "/tmp/dut");
    CHECK(st == 0 && strstr(out, "\t/tmp/dut/sub\n") != NULL && strstr(out, "f1") == NULL, "du: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/du", "-a", "/tmp/dut");
    CHECK(st == 0 && strstr(out, "\t/tmp/dut/f1\n") != NULL && strstr(out, "\t/tmp/dut/sub/f2\n") != NULL,
          "du -a: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/du", "-d", "0", "/tmp/dut");
    CHECK(st == 0 && strstr(out, "sub") == NULL && strstr(out, "\t/tmp/dut\n") != NULL, "du -d 0: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/du", "-sc", "-h", "/tmp/dut/f1", "/tmp/dut/sub");
    CHECK(st == 0 && strstr(out, "\ttotal\n") != NULL && strstr(out, "K\t") != NULL, "du -sch: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/du", "/tmp/dut/none");
    CHECK(st == 1, "du missing status %d", st);
    free(out);
    unlink("/tmp/dut/sub/f2");
    unlink("/tmp/dut/f1");
    rmdir("/tmp/dut/sub");
    rmdir("/tmp/dut");
}

static void test_lsblk(void)
{
    int st;
    char *out;

    if (access("/proc/partitions", R_OK) < 0) {
        printf("SKIP: lsblk: no /proc/partitions\n");
        return;
    }
    out = RUN(&st, "/bin/lsblk");
    CHECK(st == 0 && strncmp(out, "NAME", 4) == 0 && strstr(out, " disk ") != NULL &&
          strstr(out, " part ") != NULL && strstr(out, " /\n") != NULL, "lsblk: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/lsblk", "-f");
    CHECK(st == 0 && strstr(out, "FSTYPE") != NULL, "lsblk -f: [%s]", out);
    free(out);
}

static void test_mount(void)
{
    int st;
    char *out;
    struct stat sb;

    if (access("/proc/mounts", R_OK) < 0) {
        printf("SKIP: mount: no /proc/mounts\n");
        return;
    }
    out = RUN(&st, "/bin/mount");
    CHECK(st == 0 && strstr(out, " on / type ") != NULL, "mount: [%s]", out);
    free(out);
    mkdir("/tmp/mnt", 0755);
    umount("/tmp/mnt");     /* leftover of an interrupted run */
    if (mount("none", "/tmp/mnt", "tmpfs", 0, NULL) < 0) {
        printf("SKIP: mount -t tmpfs: %s\n", strerror(errno));
        rmdir("/tmp/mnt");
        return;
    }
    umount("/tmp/mnt");
    EXPECT_OUT("", 0, NULL, "/bin/mount", "-t", "tmpfs", "none", "/tmp/mnt");
    out = RUN(&st, "/bin/mount", "-t", "tmpfs");
    CHECK(st == 0 && strstr(out, "none on /tmp/mnt type tmpfs (rw)\n") != NULL, "mount -t tmpfs: [%s]", out);
    free(out);
    prog_write_file("/tmp/mnt/inside", "x\n");
    CHECK(stat("/tmp/mnt/inside", &sb) == 0, "file on the tmpfs");
    out = RUN(&st, "/bin/df", "/tmp/mnt");
    CHECK(st == 0 && strstr(out, "/tmp/mnt\n") != NULL, "df /tmp/mnt: [%s]", out);
    free(out);
    EXPECT_OUT("", 0, NULL, "/bin/umount", "/tmp/mnt");
    CHECK(stat("/tmp/mnt/inside", &sb) < 0, "file still there after umount");
    EXPECT_OUT("", 1, NULL, "/bin/umount", "/tmp/mnt");
    EXPECT_OUT("", 0, NULL, "/bin/mount", "-o", "ro", "-t", "tmpfs", "none", "/tmp/mnt");
    out = RUN(&st, "/bin/mount");
    CHECK(strstr(out, "/tmp/mnt type tmpfs (ro)") != NULL, "mount -o ro: [%s]", out);
    free(out);
    EXPECT_OUT("", 0, NULL, "/bin/umount", "/tmp/mnt");
    rmdir("/tmp/mnt");
    EXPECT_OUT("", 1, NULL, "/bin/mount", "-t", "nofs", "none", "/tmp");
}

int main(void)
{
    test_free();
    test_df();
    test_du();
    test_lsblk();
    test_mount();
    return prog_done("memdisk");
}
