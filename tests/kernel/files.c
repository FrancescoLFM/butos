/* File system calls on FAT32: create/read/write/seek/append/truncate/unlink/mkdir/rmdir/getdents/stat/rename/dup */
#include "rt.h"

static int find_entry(const char *dir, const char *name, unsigned char *type)
{
    char buf[1024];
    long fd = sc3(open, dir, O_RDONLY | O_DIRECTORY, 0), n;
    int found = 0;

    CHECK(fd >= 0);
    while ((n = sc3(getdents, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < n;) {
            struct butos_dirent *d = (struct butos_dirent *) (buf + off);

            CHECK(d->d_reclen > 0 && d->d_reclen % 4 == 0);
            if (!strcmp(d->d_name, name)) {
                found++;
                if (type)
                    *type = d->d_type;
            }
            off += d->d_reclen;
        }
    }
    CHECK_EQ(n, 0);
    sc1(close, fd);
    return found;
}

int main(int argc, char **argv, char **envp)
{
    static char buf[20000], big[20000];
    struct stat st;
    unsigned char type = 0;
    long fd, fd2;

    (void) argc;
    (void) argv;
    (void) envp;

    sc1(unlink, "/tmp/ftest/a.txt");
    sc1(unlink, "/tmp/ftest/b.txt");
    sc1(rmdir, "/tmp/ftest/sub");
    sc1(rmdir, "/tmp/ftest");

    CHECK_EQ(sc2(mkdir, "/tmp/ftest", 0755), 0);
    CHECK_EQ(sc2(mkdir, "/tmp/ftest", 0755), -EEXIST);
    CHECK_EQ(sc2(stat, "/tmp/ftest", &st), 0);
    CHECK(S_ISDIR(st.st_mode));
    CHECK_EQ(sc1(chdir, "/tmp/ftest"), 0);
    CHECK_EQ(sc2(getcwd, buf, sizeof(buf)), 11);
    CHECK(!strcmp(buf, "/tmp/ftest"));
    CHECK_EQ(sc2(getcwd, buf, 5), -ERANGE);

    /* Create, write, reopen and read back (relative path) */
    fd = sc3(open, "a.txt", O_WRONLY | O_CREAT | O_EXCL, 0644);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(write, fd, "hello world", 11), 11);
    CHECK_EQ(sc3(read, fd, buf, 5), -EBADF);
    CHECK_EQ(sc1(close, fd), 0);
    CHECK_EQ(sc1(close, fd), -EBADF);
    CHECK_EQ(sc3(open, "a.txt", O_WRONLY | O_CREAT | O_EXCL, 0644), -EEXIST);
    CHECK_EQ(sc3(open, "missing.txt", O_RDONLY, 0), -ENOENT);
    CHECK_EQ(sc3(open, "/tmp/nodir/x", O_RDONLY | O_CREAT, 0644), -ENOENT);

    fd = sc3(open, "a.txt", O_RDWR, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(read, fd, buf, sizeof(buf)), 11);
    CHECK(!memcmp(buf, "hello world", 11));
    CHECK_EQ(sc3(read, fd, buf, sizeof(buf)), 0);
    CHECK_EQ(sc3(lseek, fd, 6, SEEK_SET), 6);
    CHECK_EQ(sc3(write, fd, "WORLD!", 6), 6);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_CUR), 12);
    CHECK_EQ(sc3(lseek, fd, -2, SEEK_END), 10);
    CHECK_EQ(sc3(lseek, fd, -20, SEEK_SET), -EINVAL);
    CHECK_EQ(sc3(lseek, fd, 0, 7), -EINVAL);
    CHECK_EQ(sc4(pread, fd, buf, 12, 0), 12);
    CHECK(!memcmp(buf, "hello WORLD!", 12));
    CHECK_EQ(sc4(pwrite, fd, "H", 1, 0), 1);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_CUR), 10);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK(S_ISREG(st.st_mode));
    CHECK_EQ(st.st_size, 12);

    /* Seeking past the end and writing leaves a zero-filled hole */
    CHECK_EQ(sc3(lseek, fd, 5000, SEEK_SET), 5000);
    CHECK_EQ(sc3(write, fd, "end", 3), 3);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, 5003);
    CHECK_EQ(sc4(pread, fd, buf, 5003, 0), 5003);
    CHECK(!memcmp(buf, "Hello WORLD!", 12));
    for (int i = 12; i < 5000; i++)
        if (buf[i] != 0)
            fail("hole byte %d is %d", i, buf[i]);
    CHECK(!memcmp(buf + 5000, "end", 3));

    /* ftruncate both ways */
    CHECK_EQ(sc2(ftruncate, fd, 5), 0);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, 5);
    CHECK_EQ(sc2(ftruncate, fd, 1000), 0);
    CHECK_EQ(sc4(pread, fd, buf, 1000, 0), 1000);
    CHECK(!memcmp(buf, "Hello", 5) && buf[5] == 0 && buf[999] == 0);
    CHECK_EQ(sc1(close, fd), 0);

    /* O_TRUNC and O_APPEND */
    fd = sc3(open, "a.txt", O_WRONLY | O_TRUNC, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, 0);
    CHECK_EQ(sc3(write, fd, "one\n", 4), 4);
    sc1(close, fd);
    fd = sc3(open, "a.txt", O_WRONLY | O_APPEND, 0);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_SET), 0);
    CHECK_EQ(sc3(write, fd, "two\n", 4), 4);
    sc1(close, fd);
    CHECK_EQ(read_file("a.txt", buf, sizeof(buf)), 8);
    CHECK(!strcmp(buf, "one\ntwo\n"));

    /* Large file spanning many clusters, written in odd-sized pieces */
    for (int i = 0; i < (int) sizeof(big); i++)
        big[i] = (char) (i * 13 + 1);
    fd = sc3(open, "b.txt", O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0);
    for (int off = 0; off < (int) sizeof(big); off += 777) {
        int n = sizeof(big) - off < 777 ? (int) sizeof(big) - off : 777;
        CHECK_EQ(sc3(write, fd, big + off, n), n);
    }
    CHECK_EQ(sc1(fsync, fd), 0);
    CHECK_EQ(sc3(lseek, fd, 0, SEEK_SET), 0);
    CHECK_EQ(read_full((int) fd, buf, sizeof(buf)), (long) sizeof(big));
    CHECK(!memcmp(buf, big, sizeof(big)));
    sc1(close, fd);

    /* dup shares the offset */
    fd = sc3(open, "b.txt", O_RDONLY, 0);
    fd2 = sc1(dup, fd);
    CHECK(fd2 > fd);
    CHECK_EQ(sc3(read, fd, buf, 100), 100);
    CHECK_EQ(sc3(lseek, fd2, 0, SEEK_CUR), 100);
    CHECK_EQ(sc2(dup2, fd, 20), 20);
    CHECK_EQ(sc3(lseek, 20, 0, SEEK_CUR), 100);
    CHECK_EQ(sc3(fcntl, fd, F_DUPFD, 30), 30);
    CHECK_EQ(sc2(dup2, fd, 256), -EBADF);
    CHECK_EQ(sc1(dup, 63), -EBADF);
    sc1(close, 20);
    sc1(close, 30);
    sc1(close, fd2);
    sc1(close, fd);

    /* Directories */
    CHECK_EQ(sc2(mkdir, "sub", 0755), 0);
    CHECK(find_entry(".", "a.txt", &type) == 1 && type == DT_REG);
    CHECK(find_entry(".", "sub", &type) == 1 && type == DT_DIR);
    CHECK(find_entry(".", ".", NULL) == 1 && find_entry(".", "..", NULL) == 1);
    CHECK_EQ(sc3(open, "sub", O_WRONLY, 0), -EISDIR);
    CHECK_EQ(sc3(open, "a.txt", O_RDONLY | O_DIRECTORY, 0), -ENOTDIR);
    CHECK_EQ(sc1(chdir, "a.txt"), -ENOTDIR);
    fd = sc3(open, "sub", O_RDONLY | O_DIRECTORY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(read, fd, buf, 10), -EISDIR);
    CHECK_EQ(sc1(fchdir, fd), 0);
    sc1(close, fd);
    CHECK_EQ(sc2(getcwd, buf, sizeof(buf)), 15);
    CHECK(!strcmp(buf, "/tmp/ftest/sub"));
    CHECK_EQ(sc2(stat, "../a.txt", &st), 0);
    CHECK_EQ(st.st_size, 8);
    CHECK_EQ(sc1(chdir, ".."), 0);

    /* Rename */
    CHECK_EQ(sc2(rename, "a.txt", "sub/c.txt"), 0);
    CHECK_EQ(sc2(stat, "a.txt", &st), -ENOENT);
    CHECK_EQ(read_file("sub/c.txt", buf, sizeof(buf)), 8);
    CHECK_EQ(sc2(rename, "sub/c.txt", "a.txt"), 0);

    /* rmdir only on empty dirs, unlink only on files */
    CHECK_EQ(write_file("sub/x.txt", "x", 1), 1);
    CHECK_EQ(sc1(rmdir, "sub"), -ENOTEMPTY);
    CHECK_EQ(sc1(unlink, "sub"), -EISDIR);
    CHECK_EQ(sc1(rmdir, "a.txt"), -ENOTDIR);
    CHECK_EQ(sc1(unlink, "sub/x.txt"), 0);
    CHECK_EQ(sc1(rmdir, "sub"), 0);
    CHECK_EQ(find_entry(".", "sub", NULL), 0);

    /* access */
    CHECK_EQ(sc2(access, "a.txt", F_OK), 0);
    CHECK_EQ(sc2(access, "a.txt", R_OK | W_OK), 0);
    CHECK_EQ(sc2(access, "nothing", F_OK), -ENOENT);

    /* Many files in one directory make it grow past one cluster */
    for (int i = 0; i < 40; i++) {
        char name[16];

        rt_snprintf(name, sizeof(name), "f%d.txt", i);
        CHECK_EQ(write_file(name, name, strlen(name)), (long) strlen(name));
    }
    CHECK_EQ(find_entry(".", "f39.txt", NULL), 1);
    for (int i = 0; i < 40; i++) {
        char name[16];

        rt_snprintf(name, sizeof(name), "f%d.txt", i);
        CHECK_EQ(read_file(name, buf, sizeof(buf)), (long) strlen(name));
        CHECK(!strcmp(buf, name));
        CHECK_EQ(sc1(unlink, name), 0);
    }

    CHECK_EQ(sc1(unlink, "a.txt"), 0);
    CHECK_EQ(sc1(unlink, "b.txt"), 0);
    CHECK_EQ(sc1(unlink, "a.txt"), -ENOENT);
    CHECK_EQ(sc1(chdir, "/tmp"), 0);
    CHECK_EQ(sc1(rmdir, "/tmp/ftest"), 0);
    CHECK_EQ(sc2(stat, "/tmp/ftest", &st), -ENOENT);
    return 0;
}
