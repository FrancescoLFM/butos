/* /dev: memory devices, block devices, terminals, the directory itself */
#include "fsutil.h"

static unsigned char buf[4096], buf2[4096];

int main(int argc, char **argv, char **envp)
{
    struct stat st;
    long fd;
    int differ = 0;

    (void) argc;
    (void) argv;
    (void) envp;

    /* null */
    fd = sc3(open, "/dev/null", O_RDWR, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(write, fd, "discard", 7), 7);
    CHECK_EQ(sc3(read, fd, buf, sizeof(buf)), 0);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFCHR);
    CHECK_EQ(st.st_rdev, (1 << 8) | 3);
    sc1(close, fd);

    /* zero */
    fd = sc3(open, "/dev/zero", O_RDWR, 0);
    memset(buf, 0xAA, sizeof(buf));
    CHECK_EQ(sc3(read, fd, buf, sizeof(buf)), sizeof(buf));
    for (unsigned i = 0; i < sizeof(buf); i++)
        CHECK_EQ(buf[i], 0);
    CHECK_EQ(sc3(write, fd, buf, 10), 10);
    sc1(close, fd);

    /* full */
    fd = sc3(open, "/dev/full", O_RDWR, 0);
    CHECK_EQ(sc3(write, fd, "x", 1), -ENOSPC);
    CHECK_EQ(sc3(read, fd, buf, 16), 16);
    sc1(close, fd);

    /* urandom: two reads differ and are not all zero */
    fd = sc3(open, "/dev/urandom", O_RDONLY, 0);
    CHECK_EQ(sc3(read, fd, buf, 256), 256);
    CHECK_EQ(sc3(read, fd, buf2, 256), 256);
    for (int i = 0; i < 256; i++)
        differ += buf[i] != buf2[i];
    CHECK(differ > 200);
    sc1(close, fd);
    CHECK_EQ(sc2(stat, "/dev/random", &st), 0);

    /* Block devices: the MBR of the whole disk */
    fd = sc3(open, "/dev/hda", O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFBLK);
    CHECK(st.st_size > 64L * 1024 * 1024);
    CHECK_EQ(read_full((int) fd, buf, 512), 512);
    CHECK_EQ(buf[510], 0x55);
    CHECK_EQ(buf[511], 0xAA);
    sc1(close, fd);
    /* The root partition (first field of /proc/mounts) starts with a FAT32 boot sector */
    {
        char root[32];
        int i;

        CHECK(read_file("/proc/mounts", (char *) buf, sizeof(buf)) > 0);
        for (i = 0; buf[i] != ' ' && i < 31; i++)
            root[i] = (char) buf[i];
        root[i] = '\0';
        CHECK(!strncmp(root, "/dev/hda", 8));
        fd = sc3(open, root, O_RDONLY, 0);
        CHECK(fd >= 0);
        CHECK_EQ(sc4(pread, fd, buf, 512, 0), 512);
        CHECK(!memcmp(buf + 82, "FAT32   ", 8));
        CHECK_EQ(sc3(lseek, fd, 0, SEEK_END), file_size(root));
    }
    sc1(close, fd);

    /* Terminals */
    CHECK_EQ(sc2(stat, "/dev/console", &st), 0);
    CHECK_EQ(st.st_rdev, (5 << 8) | 1);
    CHECK_EQ(sc2(stat, "/dev/ttyS0", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFCHR);

    /* fd links */
    CHECK_EQ(sc3(readlink, "/dev/stdin", buf, sizeof(buf)), 15);
    CHECK(!memcmp(buf, "/proc/self/fd/0", 15));
    CHECK_EQ(sc2(lstat, "/dev/fd", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFLNK);

    /* The directory */
    CHECK(dir_has("/dev", "null"));
    CHECK(dir_has("/dev", "zero"));
    CHECK(dir_has("/dev", "full"));
    CHECK(dir_has("/dev", "urandom"));
    CHECK(dir_has("/dev", "console"));
    CHECK(dir_has("/dev", "tty"));
    CHECK(dir_has("/dev", "ttyS0"));
    CHECK(dir_has("/dev", "hda"));
    CHECK(dir_has("/dev", "hda1"));
    CHECK_EQ(sc3(open, "/dev/newfile", O_CREAT | O_WRONLY, 0644) < 0, 1);
    CHECK_EQ(sc3(open, "/dev/nothing", O_RDONLY, 0), -ENOENT);
    CHECK_EQ(sc1(unlink, "/dev/null") < 0, 1);
    /* chmod is accepted */
    CHECK_EQ(sc2(chmod, "/dev/null", 0666), 0);

    rt_printf("devfs: ok\n");
    return 0;
}
