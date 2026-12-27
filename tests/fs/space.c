/* statvfs, free space after a big file comes and goes, timestamps, modes, open flags */
#include "fsutil.h"

#define BIG     (8L * 1024 * 1024)
#define CHUNK   (64 * 1024)

static char chunk[CHUNK], back[CHUNK];

static void check_statvfs(const char *path, const char *type)
{
    struct statvfs sv;

    CHECK_EQ(sc2(statvfs, path, &sv), 0);
    CHECK(!strcmp(sv.f_fstype, type));
    CHECK(sv.f_frsize > 0 && sv.f_bsize > 0);
    CHECK(sv.f_blocks > 0);
    CHECK(sv.f_bfree <= sv.f_blocks);
    CHECK(sv.f_bavail <= sv.f_bfree);
    CHECK(sv.f_namemax >= 255);
    CHECK_EQ(sv.f_flag & ST_RDONLY, 0);
}

static void big_file(const char *dir)
{
    char path[256];
    unsigned long before, full, after;
    long fd;

    fresh_dir(dir);
    rt_snprintf(path, sizeof(path), "%s/big.bin", dir);
    before = free_bytes(dir);
    CHECK(before > (unsigned long) BIG * 2);
    fd = sc3(open, path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    CHECK(fd >= 0);
    for (long off = 0; off < BIG; off += CHUNK) {
        for (int i = 0; i < CHUNK; i += 4)
            *(long *) (chunk + i) = off + i;
        CHECK_EQ(write_full((int) fd, chunk, CHUNK), CHUNK);
    }
    CHECK_EQ(sc1(fsync, fd), 0);
    CHECK_EQ(sc1(close, fd), 0);
    CHECK_EQ(file_size(path), BIG);
    full = free_bytes(dir);
    CHECK(before - full >= (unsigned long) BIG);
    CHECK(before - full < (unsigned long) BIG + 256 * 1024);

    /* Spot checks of the content */
    fd = sc3(open, path, O_RDONLY, 0);
    for (long off = 0; off < BIG; off += BIG / 8 + CHUNK) {
        CHECK_EQ(sc3(lseek, fd, off & ~(CHUNK - 1L), SEEK_SET), off & ~(CHUNK - 1L));
        CHECK_EQ(read_full((int) fd, back, CHUNK), CHUNK);
        for (int i = 0; i < CHUNK; i += 4)
            CHECK_EQ(*(long *) (back + i), (off & ~(CHUNK - 1L)) + i);
    }
    sc1(close, fd);

    CHECK_EQ(sc1(unlink, path), 0);
    after = free_bytes(dir);
    CHECK_EQ(after, before);
    CHECK_EQ(sc1(rmdir, dir), 0);
}

static void times_and_modes(const char *dir, int fat)
{
    char path[256], lpath[256];
    struct stat st, st2;
    struct utimbuf ut;
    long fd;

    fresh_dir(dir);
    rt_snprintf(path, sizeof(path), "%s/stamped", dir);
    CHECK(write_file(path, "a", 1) == 1);
    CHECK_EQ(sc2(stat, path, &st), 0);
    CHECK(st.st_mtime > 1600000000);
    /* FAT keeps 2 second resolution */
    sleep_ms(2100);
    CHECK(write_file(path, "bb", 2) == 2);
    CHECK_EQ(sc2(stat, path, &st2), 0);
    CHECK(st2.st_mtime > st.st_mtime);

    /* utime */
    ut.actime = 1000000000;
    ut.modtime = 1200000000;
    CHECK_EQ(sc2(utime, path, &ut), 0);
    CHECK_EQ(sc2(stat, path, &st), 0);
    CHECK_EQ(st.st_mtime, 1200000000);
    CHECK_EQ(sc2(utime, path, NULL), 0);
    CHECK_EQ(sc2(stat, path, &st), 0);
    CHECK(st.st_mtime >= st2.st_mtime);

    /* Read-only files: no write access (but for root), and they can be read and removed */
    CHECK_EQ(sc2(chmod, path, 0444), 0);
    CHECK_EQ(sc2(stat, path, &st), 0);
    CHECK_EQ(st.st_mode & 0222, 0);
    CHECK_EQ(sc2(access, path, R_OK), 0);
    CHECK_EQ(sc2(access, path, W_OK), 0);
    CHECK_EQ(sc3(setresuid, -1, 1000, -1), 0);
    CHECK_EQ(sc3(open, path, O_WRONLY, 0), -EACCES);
    CHECK_EQ(sc3(open, path, O_RDWR | O_TRUNC, 0), -EACCES);
    CHECK_EQ(sc3(setresuid, -1, 0, -1), 0);
    fd = sc3(open, path, O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc2(fchmod, fd, 0644), 0);
    sc1(close, fd);
    CHECK_EQ(sc2(access, path, W_OK), 0);
    CHECK_EQ(sc2(chmod, path, 0444), 0);
    CHECK_EQ(sc1(unlink, path), 0);
    {
        /* Every permission bit is kept */
        CHECK(write_file(path, "x", 1) == 1);
        CHECK_EQ(sc2(chmod, path, 0751), 0);
        CHECK_EQ(sc2(stat, path, &st), 0);
        CHECK_EQ(st.st_mode & 07777, 0751);
        CHECK_EQ(sc1(unlink, path), 0);
    }
    CHECK_EQ(sc2(access, path, F_OK), -ENOENT);

    /* umask applies to new files */
    {
        long old = sc1(umask, 0277);

        fd = sc3(open, path, O_CREAT | O_WRONLY, 0666);
        CHECK(fd >= 0);
        sc1(close, fd);
        sc1(umask, old);
        CHECK_EQ(sc2(stat, path, &st), 0);
        CHECK_EQ(st.st_mode & 0222, 0);
        CHECK_EQ(sc2(chmod, path, 0644), 0);
        CHECK_EQ(sc1(unlink, path), 0);
    }

    /* O_EXCL, O_DIRECTORY, O_NOFOLLOW */
    fd = sc3(open, path, O_CREAT | O_EXCL | O_WRONLY, 0644);
    CHECK(fd >= 0);
    sc1(close, fd);
    CHECK_EQ(sc3(open, path, O_CREAT | O_EXCL | O_WRONLY, 0644), -EEXIST);
    CHECK_EQ(sc3(open, path, O_RDONLY | O_DIRECTORY, 0), -ENOTDIR);
    fd = sc3(open, dir, O_RDONLY | O_DIRECTORY, 0);
    CHECK(fd >= 0);
    sc1(close, fd);
    CHECK_EQ(sc3(open, dir, O_WRONLY, 0), -EISDIR);
    rt_snprintf(lpath, sizeof(lpath), "%s/stamped/", dir);
    CHECK_EQ(sc3(open, lpath, O_RDONLY, 0), -ENOTDIR);
    rt_snprintf(lpath, sizeof(lpath), "%s/missing/x", dir);
    CHECK_EQ(sc3(open, lpath, O_CREAT | O_WRONLY, 0644), -ENOENT);
    rt_snprintf(lpath, sizeof(lpath), "%s/stamped/x", dir);
    CHECK_EQ(sc3(open, lpath, O_CREAT | O_WRONLY, 0644), -ENOTDIR);
    rt_snprintf(lpath, sizeof(lpath), "%s/link", dir);
    if (fat) {
        CHECK_EQ(sc2(symlink, "stamped", lpath), -EPERM);
        CHECK_EQ(sc2(link, path, lpath), -EPERM);
    } else {
        CHECK_EQ(sc2(symlink, "stamped", lpath), 0);
        CHECK_EQ(sc3(open, lpath, O_RDONLY | O_NOFOLLOW, 0), -ELOOP);
        fd = sc3(open, lpath, O_RDONLY, 0);
        CHECK(fd >= 0);
        sc1(close, fd);
    }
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
    check_statvfs("/", "ext2");
    check_statvfs("/fat", "fat32");
    check_statvfs("/tmp", "tmpfs");
    {
        struct statvfs a, b;
        long fd = sc3(open, "/", O_RDONLY | O_DIRECTORY, 0);

        CHECK_EQ(sc2(fstatvfs, fd, &a), 0);
        CHECK_EQ(sc2(statvfs, "/", &b), 0);
        CHECK_EQ(a.f_blocks, b.f_blocks);
        CHECK(a.f_fsid != 0 || b.f_fsid == 0);
        sc1(close, fd);
    }
    big_file(FAT_SCRATCH "/space");
    big_file(TMP_SCRATCH "/space");
    big_file(ROOT_SCRATCH "/space");
    times_and_modes(FAT_SCRATCH "/modes", 1);
    times_and_modes(TMP_SCRATCH "/modes", 0);
    times_and_modes(ROOT_SCRATCH "/modes", 0);
    rt_printf("space: ok\n");
    return 0;
}
