/* Unlinking a file that is still open: the data lives until the last close */
#include "fsutil.h"

static char data[20000], buf[20000];

static void unlink_open(const char *dir)
{
    char path[256];
    struct stat st;
    unsigned long before, during, after;
    long fd, fd2;

    fresh_dir(dir);
    rt_snprintf(path, sizeof(path), "%s/doomed file", dir);
    for (unsigned i = 0; i < sizeof(data); i++)
        data[i] = (char) (i * 13 + 5);
    before = free_bytes(dir);
    CHECK(write_file(path, data, sizeof(data)) == (long) sizeof(data));
    fd = sc3(open, path, O_RDWR, 0);
    CHECK(fd >= 0);
    fd2 = sc3(open, path, O_RDONLY, 0);
    CHECK(fd2 >= 0);
    during = free_bytes(dir);
    CHECK(during < before);

    CHECK_EQ(sc1(unlink, path), 0);
    CHECK_EQ(file_size(path), -ENOENT);
    CHECK(!dir_has(dir, "doomed file"));
    CHECK_EQ(sc1(unlink, path), -ENOENT);
    /* The directory looks empty already */
    CHECK_EQ(for_each_entry(dir, NULL, NULL), 0);

    /* Still readable and writable through the descriptors */
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, sizeof(data));
    CHECK_EQ(read_full((int) fd, buf, sizeof(buf)), sizeof(data));
    CHECK(!memcmp(buf, data, sizeof(data)));
    CHECK_EQ(sc3(lseek, fd, 100, SEEK_SET), 100);
    CHECK_EQ(sc3(write, fd, "PATCH", 5), 5);
    CHECK_EQ(sc3(lseek, fd2, 100, SEEK_SET), 100);
    CHECK_EQ(sc3(read, fd2, buf, 5), 5);
    CHECK(!memcmp(buf, "PATCH", 5));

    /* A new file with the same name is a different file */
    CHECK(write_file(path, "new", 3) == 3);
    CHECK_EQ(file_size(path), 3);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, sizeof(data));
    CHECK_EQ(sc1(unlink, path), 0);

    CHECK_EQ(sc1(close, fd), 0);
    /* One descriptor left: space not back yet on FAT (tmpfs frees pages at the last close too) */
    CHECK_EQ(sc3(lseek, fd2, 0, SEEK_SET), 0);
    CHECK_EQ(read_full((int) fd2, buf, 10), 10);
    CHECK_EQ(sc1(close, fd2), 0);
    after = free_bytes(dir);
    CHECK_EQ(after, before);
    CHECK_EQ(sc1(rmdir, dir), 0);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, FAT_SCRATCH, 0755);
    sc2(mkdir, TMP_SCRATCH, 0755);
    unlink_open(FAT_SCRATCH "/unl");
    unlink_open(TMP_SCRATCH "/unl");
    unlink_open(ROOT_SCRATCH "/unl");
    rt_printf("unlink: ok\n");
    return 0;
}
