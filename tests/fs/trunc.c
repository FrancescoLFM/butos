/* truncate/ftruncate, writes past the end (holes read as zeros), O_APPEND, O_TRUNC */
#include "fsutil.h"

static char buf[12000], zero[12000];

static void sizes(const char *dir)
{
    char path[256];
    long fd;

    fresh_dir(dir);
    rt_snprintf(path, sizeof(path), "%s/t", dir);
    CHECK(write_file(path, "0123456789", 10) == 10);

    /* Grow: zeros */
    CHECK_EQ(sc2(truncate, path, 5000), 0);
    CHECK_EQ(file_size(path), 5000);
    CHECK_EQ(read_file(path, buf, sizeof(buf)), 5000);
    CHECK(!memcmp(buf, "0123456789", 10));
    CHECK(!memcmp(buf + 10, zero, 4990));

    /* Shrink, then grow again: the cut part reads as zeros */
    CHECK_EQ(sc2(truncate, path, 4), 0);
    CHECK_EQ(file_size(path), 4);
    CHECK_EQ(sc2(truncate, path, 9), 0);
    CHECK_EQ(read_file(path, buf, sizeof(buf)), 9);
    CHECK(!memcmp(buf, "0123\0\0\0\0\0", 9));
    CHECK_EQ(sc2(truncate, path, 0), 0);
    CHECK_EQ(file_size(path), 0);
    CHECK_EQ(sc2(truncate, path, -1), -EINVAL);

    /* ftruncate needs a writable descriptor */
    fd = sc3(open, path, O_RDONLY, 0);
    CHECK_EQ(sc2(ftruncate, fd, 10), -EBADF);
    sc1(close, fd);
    fd = sc3(open, path, O_RDWR, 0);
    CHECK_EQ(sc2(ftruncate, fd, 3000), 0);
    CHECK_EQ(file_size(path), 3000);

    /* lseek past the end, then write: the gap is zeros */
    CHECK_EQ(sc3(lseek, fd, 10000, SEEK_SET), 10000);
    CHECK_EQ(sc3(write, fd, "tail", 4), 4);
    CHECK_EQ(file_size(path), 10004);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_SET), 0);
    CHECK_EQ(read_full((int) fd, buf, sizeof(buf)), 10004);
    CHECK(!memcmp(buf, zero, 10000));
    CHECK(!memcmp(buf + 10000, "tail", 4));
    CHECK_EQ(sc3(lseek, fd, -4, SEEK_END), 10000);
    CHECK_EQ(sc3(lseek, fd, -20000, SEEK_END), -EINVAL);
    /* pwrite past the end, the offset stays */
    CHECK_EQ(sc4(pwrite, fd, "P", 1, 12000), 1);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_CUR), 10000);
    CHECK_EQ(file_size(path), 12001);
    sc1(close, fd);

    /* O_APPEND always writes at the end */
    fd = sc3(open, path, O_WRONLY | O_APPEND, 0);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_SET), 0);
    CHECK_EQ(sc3(write, fd, "END", 3), 3);
    sc1(close, fd);
    CHECK_EQ(file_size(path), 12004);

    /* O_TRUNC */
    fd = sc3(open, path, O_WRONLY | O_TRUNC, 0);
    CHECK(fd >= 0);
    sc1(close, fd);
    CHECK_EQ(file_size(path), 0);

    /* Truncating a directory */
    CHECK_EQ(sc2(truncate, dir, 0), -EISDIR);
    rmtree(dir);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, FAT_SCRATCH, 0755);
    sc2(mkdir, TMP_SCRATCH, 0755);
    sizes(FAT_SCRATCH "/trunc");
    sizes(TMP_SCRATCH "/trunc");
    sizes(ROOT_SCRATCH "/trunc");
    rt_printf("trunc: ok\n");
    return 0;
}
