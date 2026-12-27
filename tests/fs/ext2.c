/*
 * What only ext2 has among the filesystems on a disk: symbolic and hard links that
 * survive a reboot, holes, sockets, files behind three levels of pointers, disk full.
 * The second part is on /dev/hda4, with blocks of 1 KiB (if the image has it).
 */
#include "fsutil.h"

#define KEEP    "/ext2-keep"
#define SMALL   ROOT_SCRATCH "/small"

static char buf[70000], path[600], name[300];

static void check_text(const char *file, const char *text)
{
    CHECK_EQ(read_file(file, buf, sizeof(buf)), strlen(text));
    CHECK(!strcmp(buf, text));
}

/* Links of the two kinds on the disk: short ones are in the inode, long ones aren't */
static void check_links(void)
{
    struct stat st, st2;

    CHECK_EQ(sc2(stat, KEEP "/file", &st), 0);
    CHECK_EQ(sc2(stat, KEEP "/dir/hard", &st2), 0);
    CHECK_EQ(st.st_ino, st2.st_ino);
    CHECK_EQ(st.st_nlink, 2);
    CHECK_EQ(sc2(lstat, KEEP "/short", &st), 0);
    CHECK_EQ(st.st_mode, S_IFLNK | 0777);
    CHECK_EQ(st.st_size, 9);
    CHECK_EQ(st.st_blocks, 0);
    check_text(KEEP "/short", "the file");
    CHECK_EQ(sc2(lstat, KEEP "/long", &st), 0);
    CHECK(st.st_size > 200 && st.st_blocks > 0);
    CHECK_EQ(sc3(readlink, KEEP "/long", buf, sizeof(buf)), st.st_size);
    check_text(KEEP "/long", "the file");
    /* Exactly the first length that isn't in the inode, and the last that is */
    for (int len = 59; len <= 60; len++) {
        rt_snprintf(path, sizeof(path), KEEP "/len%d", len);
        CHECK_EQ(sc2(lstat, path, &st), 0);
        CHECK_EQ(st.st_size, len);
        CHECK_EQ(st.st_blocks != 0, len == 60);
        check_text(path, "the file");
    }
    CHECK_EQ(dir_has(KEEP "/dirlink/", "hard"), 1);
    CHECK_EQ(sc2(lstat, KEEP "/sock", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFSOCK);
    CHECK_EQ(sc3(open, KEEP "/sock", O_RDONLY, 0), -ENXIO);
}

static void links(void)
{
    struct stat st;
    struct { unsigned short family; char path[108]; } addr = { 1, KEEP "/sock" };
    long fd, args[3];

    if (sc2(stat, KEEP, &st) == 0) {
        check_links();
        rt_printf("ext2: the links of the previous boot are there\n");
    }
    fresh_dir(KEEP);
    CHECK_EQ(sc2(mkdir, KEEP "/dir", 0755), 0);
    CHECK(write_file(KEEP "/file", "the file", 8) == 8);
    CHECK_EQ(sc2(link, KEEP "/file", KEEP "/dir/hard"), 0);
    CHECK_EQ(sc2(symlink, "dir//hard", KEEP "/short"), 0);
    CHECK_EQ(sc2(symlink, "dir", KEEP "/dirlink"), 0);
    name[0] = '\0';
    for (int i = 0; i < 100; i++)
        strcpy(name + i * 2, "./");
    strcpy(name + 200, "file");
    CHECK_EQ(sc2(symlink, name, KEEP "/long"), 0);
    for (int len = 59; len <= 60; len++) {
        /* An even number of characters before the name */
        int n = 0;

        if (len % 2)
            name[n++] = '.', name[n++] = '/', name[n++] = '/';
        while (n < len - 4)
            name[n++] = '.', name[n++] = '/';
        strcpy(name + n, "file");
        CHECK_EQ(strlen(name), len);
        rt_snprintf(path, sizeof(path), KEEP "/len%d", len);
        CHECK_EQ(sc2(symlink, name, path), 0);
    }
    args[0] = 1, args[1] = 1, args[2] = 0;
    fd = sc3(socket, args[0], args[1], args[2]);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(bind, fd, &addr, sizeof(addr)), 0);
    sc1(close, fd);
    check_links();

    /* Renaming a name to another of the same file does nothing, says POSIX */
    CHECK_EQ(sc2(link, KEEP "/file", KEEP "/again"), 0);
    CHECK_EQ(sc2(rename, KEEP "/file", KEEP "/again"), 0);
    CHECK_EQ(dir_has(KEEP, "file") + dir_has(KEEP, "again"), 2);
    CHECK_EQ(sc1(unlink, KEEP "/again"), 0);
    /* Links to directories count */
    CHECK_EQ(sc2(stat, KEEP, &st), 0);
    CHECK_EQ(st.st_nlink, 3);
    check_links();
}

/* Writes at offsets that need more and more levels of pointers, the rest are holes */
static void holes(const char *dir, const long *offsets, int n)
{
    unsigned long before;
    struct stat st;
    long fd;

    before = free_bytes(dir);
    rt_snprintf(path, sizeof(path), "%s/holes", dir);
    fd = sc3(open, path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    CHECK(fd >= 0);
    for (int i = 0; i < n; i++)
        CHECK_EQ(sc4(pwrite, fd, &offsets[i], 4, offsets[i]), 4);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_size, offsets[n - 1] + 4);
    CHECK(st.st_blocks <= n * 5 * (st.st_blksize / 512));
    for (int i = 0; i < n; i++) {
        long v[3];

        CHECK_EQ(sc4(pread, fd, v, 12, offsets[i] - 8), 12);
        CHECK_EQ(v[0], 0);
        CHECK_EQ(v[1], 0);
        CHECK_EQ(v[2], offsets[i]);
    }
    /* Shorter and shorter: each cut only takes what is after it */
    for (int i = n - 1; i > 0; i--) {
        long v = 0;

        CHECK_EQ(sc2(ftruncate, fd, offsets[i]), 0);
        CHECK_EQ(sc4(pread, fd, &v, 4, offsets[i - 1]), 4);
        CHECK_EQ(v, offsets[i - 1]);
    }
    CHECK_EQ(sc2(ftruncate, fd, 0), 0);
    CHECK_EQ(sc2(fstat, fd, &st), 0);
    CHECK_EQ(st.st_blocks, 0);
    sc1(close, fd);
    CHECK_EQ(sc1(unlink, path), 0);
    CHECK_EQ(free_bytes(dir), before);
}

/* Fills the disk with a file and with files, then everything has to come back */
static void full(const char *dir)
{
    unsigned long before = free_bytes(dir);
    struct statvfs sv, after;
    long fd, r, total = 0;
    int count = 0;

    CHECK_EQ(sc2(statvfs, dir, &sv), 0);
    memset(buf, 'f', sizeof(buf));
    rt_snprintf(path, sizeof(path), "%s/fill", dir);
    fd = sc3(open, path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    CHECK(fd >= 0);
    while ((r = sc3(write, fd, buf, sizeof(buf))) > 0)
        total += r;
    CHECK_EQ(r, -ENOSPC);
    CHECK_EQ(file_size(path), total);
    CHECK(total > (long) (before - before / 50));
    CHECK_EQ(sc3(write, fd, "x", 1), total % (long) sv.f_bsize ? 1 : -ENOSPC);
    rt_snprintf(path, sizeof(path), "%s/no room for this directory", dir);
    CHECK_EQ(sc2(mkdir, path, 0755), -ENOSPC);
    CHECK_EQ(sc2(ftruncate, fd, 100000), 0);
    sc1(close, fd);
    /* Empty files until there are no more inodes */
    rt_snprintf(path, sizeof(path), "%s/many", dir);
    CHECK_EQ(sc2(mkdir, path, 0755), 0);
    for (;;) {
        rt_snprintf(path, sizeof(path), "%s/many/%d", dir, count);
        fd = sc3(open, path, O_CREAT | O_EXCL | O_WRONLY, 0644);
        if (fd < 0)
            break;
        sc1(close, fd);
        count++;
    }
    CHECK_EQ(fd, -ENOSPC);
    CHECK_EQ(count, sv.f_ffree - 2);
    rt_snprintf(path, sizeof(path), "%s/many", dir);
    CHECK_EQ(for_each_entry(path, NULL, NULL), count);
    rmtree(path);
    rt_snprintf(path, sizeof(path), "%s/fill", dir);
    CHECK_EQ(sc1(unlink, path), 0);
    CHECK_EQ(sc2(statvfs, dir, &after), 0);
    CHECK_EQ(after.f_bfree, sv.f_bfree);
    CHECK_EQ(after.f_ffree, sv.f_ffree);
}

/* Random writes, truncations and reads of three files at once, checked against copies in memory */
#define RANDOM_SIZE 300000

static void random_ops(const char *dir)
{
    static unsigned char copy[3][RANDOM_SIZE];
    unsigned long seed = 12345, before = free_bytes(dir);
    long size[3] = { 0, 0, 0 }, fd[3];

    memset(copy, 0, sizeof(copy));
    for (int i = 0; i < 3; i++) {
        rt_snprintf(path, sizeof(path), "%s/random%d", dir, i);
        fd[i] = sc3(open, path, O_CREAT | O_RDWR | O_TRUNC, 0644);
        CHECK(fd[i] >= 0);
    }
    for (int n = 0; n < 3000; n++) {
        long off, len;
        int f, op;

        seed = seed * 1103515245 + 12345;
        f = (int) (seed >> 16) % 3;
        op = (int) (seed >> 20) % 16;
        seed = seed * 1103515245 + 12345;
        off = (long) (seed >> 8) % RANDOM_SIZE;
        seed = seed * 1103515245 + 12345;
        len = (long) (seed >> 8) % ((seed & 0x80) ? 20000 : 600) + 1;
        if (len > RANDOM_SIZE - off)
            len = RANDOM_SIZE - off;
        if (op < 7) {
            for (long i = 0; i < len; i++)
                copy[f][off + i] = (unsigned char) (n + i);
            CHECK_EQ(sc4(pwrite, fd[f], copy[f] + off, len, off), len);
            if (off + len > size[f])
                size[f] = off + len;
        } else if (op == 7) {
            /* Often near the end of a block, or everything */
            if (len & 1)
                off &= ~1023L;
            if (len % 16 == 0)
                off = 0;
            CHECK_EQ(sc2(ftruncate, fd[f], off), 0);
            if (off < size[f])
                memset(copy[f] + off, 0, (size_t) (size[f] - off));
            size[f] = off;
        } else {
            long want = off >= size[f] ? 0 : len < size[f] - off ? len : size[f] - off;

            CHECK_EQ(sc4(pread, fd[f], buf, len, off), want);
            CHECK(!memcmp(buf, copy[f] + off, (size_t) want));
        }
    }
    for (int i = 0; i < 3; i++) {
        CHECK_EQ(sc3(lseek, fd[i], 0, SEEK_END), size[i]);
        for (long off = 0; off < size[i]; off += (long) sizeof(buf)) {
            long want = size[i] - off < (long) sizeof(buf) ? size[i] - off : (long) sizeof(buf);

            CHECK_EQ(sc4(pread, fd[i], buf, sizeof(buf), off), want);
            CHECK(!memcmp(buf, copy[i] + off, (size_t) want));
        }
        sc1(close, fd[i]);
        rt_snprintf(path, sizeof(path), "%s/random%d", dir, i);
        CHECK_EQ(sc1(unlink, path), 0);
    }
    CHECK_EQ(free_bytes(dir), before);
}

int main(int argc, char **argv, char **envp)
{
    static const long big[] = { 8, 40000, 48 * 1024, 5000000, 4L * 1024 * 1024 * 300, 0x7FFFFFF0 };
    static const long small[] = { 8, 13000, 300000, 67383296 + 100, 200000000, 0x7FFFFFF0 };
    unsigned long before;
    struct stat st;

    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    links();
    holes(ROOT_SCRATCH, big, 6);
    random_ops(ROOT_SCRATCH);

    if (sc2(stat, "/dev/hda4", &st) == 0) {
        sc2(mkdir, SMALL, 0755);
        CHECK_EQ(sc5(mount, "/dev/hda4", SMALL, "ext2", 0, NULL), 0);
        CHECK_EQ(sc5(mount, "/dev/hda4", ROOT_SCRATCH, "ext2", 0, NULL), -EBUSY);
        CHECK_EQ(dir_has(SMALL, "lost+found"), 1);
        before = free_bytes(SMALL);
        holes(SMALL, small, 6);
        random_ops(SMALL);
        full(SMALL);
        CHECK_EQ(free_bytes(SMALL), before);
        CHECK(write_file(SMALL "/stays", "1K", 2) == 2);
        CHECK_EQ(sc1(umount, SMALL), 0);
        /* Read-only: nothing can change */
        CHECK_EQ(sc5(mount, "/dev/hda4", SMALL, "ext2", MS_RDONLY, NULL), 0);
        check_text(SMALL "/stays", "1K");
        CHECK_EQ(sc3(open, SMALL "/stays", O_WRONLY, 0), -EROFS);
        CHECK_EQ(sc1(unlink, SMALL "/stays"), -EROFS);
        CHECK_EQ(sc2(symlink, "x", SMALL "/link"), -EROFS);
        CHECK_EQ(sc1(umount, SMALL), 0);
        CHECK_EQ(sc5(mount, "/dev/hda4", SMALL, "fat32", 0, NULL), -EINVAL);
    }
    /* Not an ext2 */
    CHECK_EQ(sc5(mount, "/dev/hda1", ROOT_SCRATCH, "ext2", 0, NULL), -EINVAL);
    rt_printf("ext2: ok\n");
    return 0;
}
