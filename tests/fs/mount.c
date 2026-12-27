/* tmpfs links and symlinks, mount/umount of a tmpfs on a new directory, /proc/mounts */
#include "fsutil.h"

static char buf[4096];

static void links(void)
{
    struct stat st, st2;
    long n;

    fresh_dir(TMP_SCRATCH "/ln");
    CHECK(write_file(TMP_SCRATCH "/ln/target", "linked", 6) == 6);

    /* Hard links share the inode */
    CHECK_EQ(sc2(link, TMP_SCRATCH "/ln/target", TMP_SCRATCH "/ln/hard"), 0);
    CHECK_EQ(sc2(stat, TMP_SCRATCH "/ln/target", &st), 0);
    CHECK_EQ(sc2(stat, TMP_SCRATCH "/ln/hard", &st2), 0);
    CHECK_EQ(st.st_ino, st2.st_ino);
    CHECK_EQ(st.st_nlink, 2);
    CHECK_EQ(sc2(link, TMP_SCRATCH "/ln/target", TMP_SCRATCH "/ln/hard"), -EEXIST);
    CHECK_EQ(sc2(link, TMP_SCRATCH "/ln", TMP_SCRATCH "/ln2"), -EPERM);
    CHECK_EQ(sc2(link, TMP_SCRATCH "/ln/target", ROOT_SCRATCH "/hard"), -EXDEV);

    /* Symbolic links: relative and absolute, lstat, readlink, dangling, loops */
    CHECK_EQ(sc2(symlink, "target", TMP_SCRATCH "/ln/rel"), 0);
    CHECK_EQ(sc2(symlink, TMP_SCRATCH "/ln", TMP_SCRATCH "/ln/abs"), 0);
    CHECK_EQ(read_file(TMP_SCRATCH "/ln/rel", buf, sizeof(buf)), 6);
    CHECK_EQ(read_file(TMP_SCRATCH "/ln/abs/abs/abs/target", buf, sizeof(buf)), 6);
    CHECK_EQ(sc2(lstat, TMP_SCRATCH "/ln/rel", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFLNK);
    CHECK_EQ(st.st_size, 6);
    CHECK_EQ(sc2(stat, TMP_SCRATCH "/ln/rel", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFREG);
    n = sc3(readlink, TMP_SCRATCH "/ln/abs", buf, sizeof(buf));
    CHECK_EQ(n, strlen(TMP_SCRATCH "/ln"));
    CHECK(!memcmp(buf, TMP_SCRATCH "/ln", (size_t) n));
    CHECK_EQ(sc3(readlink, TMP_SCRATCH "/ln/target", buf, sizeof(buf)), -EINVAL);
    CHECK_EQ(sc2(symlink, "nowhere", TMP_SCRATCH "/ln/dangling"), 0);
    CHECK_EQ(file_size(TMP_SCRATCH "/ln/dangling"), -ENOENT);
    CHECK_EQ(sc2(symlink, "loop2", TMP_SCRATCH "/ln/loop1"), 0);
    CHECK_EQ(sc2(symlink, "loop1", TMP_SCRATCH "/ln/loop2"), 0);
    CHECK_EQ(file_size(TMP_SCRATCH "/ln/loop1"), -ELOOP);
    /* O_CREAT through a dangling link creates its target */
    CHECK(write_file(TMP_SCRATCH "/ln/dangling", "made", 4) == 4);
    CHECK_EQ(file_size(TMP_SCRATCH "/ln/nowhere"), 4);
    /* chdir through a link, getcwd shows the real path */
    CHECK_EQ(sc1(chdir, TMP_SCRATCH "/ln/abs"), 0);
    CHECK(sc2(getcwd, buf, sizeof(buf)) > 0);
    CHECK(!strcmp(buf, TMP_SCRATCH "/ln"));
    CHECK_EQ(sc1(chdir, "/"), 0);
    /* unlink removes the link, not the target; the last name frees the data */
    CHECK_EQ(sc1(unlink, TMP_SCRATCH "/ln/rel"), 0);
    CHECK_EQ(file_size(TMP_SCRATCH "/ln/target"), 6);
    CHECK_EQ(sc1(unlink, TMP_SCRATCH "/ln/target"), 0);
    CHECK_EQ(read_file(TMP_SCRATCH "/ln/hard", buf, sizeof(buf)), 6);
    CHECK_EQ(sc2(stat, TMP_SCRATCH "/ln/hard", &st), 0);
    CHECK_EQ(st.st_nlink, 1);
    rmtree(TMP_SCRATCH "/ln");
}

static void mounts(void)
{
    struct statvfs sv;
    long fd;

    sc1(umount, ROOT_SCRATCH "/mnt");
    fresh_dir(ROOT_SCRATCH "/mnt");
    CHECK(write_file(ROOT_SCRATCH "/mnt/under", "hidden", 6) == 6);

    CHECK_EQ(sc5(mount, "none", ROOT_SCRATCH "/mnt", "tmpfs", 0, NULL), 0);
    CHECK_EQ(sc2(statvfs, ROOT_SCRATCH "/mnt", &sv), 0);
    CHECK(!strcmp(sv.f_fstype, "tmpfs"));
    /* The covered file is hidden, the new fs starts empty */
    CHECK_EQ(file_size(ROOT_SCRATCH "/mnt/under"), -ENOENT);
    CHECK_EQ(for_each_entry(ROOT_SCRATCH "/mnt", NULL, NULL), 0);
    CHECK(write_file(ROOT_SCRATCH "/mnt/on top", "tmp", 3) == 3);
    CHECK_EQ(sc2(rename, ROOT_SCRATCH "/mnt/on top", ROOT_SCRATCH "/on top"), -EXDEV);
    /* ".." of the mounted root goes back to the directory it is on */
    CHECK_EQ(file_size(ROOT_SCRATCH "/mnt/../mnt/on top"), 3);
    CHECK_EQ(read_file("/proc/mounts", buf, sizeof(buf)) > 0, 1);
    CHECK(strstr(buf, ROOT_SCRATCH "/mnt tmpfs") != NULL);
    CHECK(strstr(buf, " / ext2 ") != NULL);
    CHECK(strstr(buf, " /tmp tmpfs ") != NULL);
    CHECK(strstr(buf, " /proc procfs ") != NULL);
    CHECK(strstr(buf, " /dev devfs ") != NULL);

    /* Busy while a file is open or it is a working directory */
    fd = sc3(open, ROOT_SCRATCH "/mnt/on top", O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc1(umount, ROOT_SCRATCH "/mnt"), -EBUSY);
    sc1(close, fd);
    CHECK_EQ(sc1(chdir, ROOT_SCRATCH "/mnt"), 0);
    CHECK_EQ(sc1(umount, ROOT_SCRATCH "/mnt"), -EBUSY);
    CHECK_EQ(sc1(chdir, "/"), 0);
    /* The mount point can't be removed */
    CHECK_EQ(sc1(rmdir, ROOT_SCRATCH "/mnt"), -EBUSY);

    CHECK_EQ(sc1(umount, ROOT_SCRATCH "/mnt"), 0);
    CHECK_EQ(sc1(umount, ROOT_SCRATCH "/mnt"), -EINVAL);
    CHECK_EQ(read_file(ROOT_SCRATCH "/mnt/under", buf, sizeof(buf)), 6);
    CHECK_EQ(file_size(ROOT_SCRATCH "/mnt/on top"), -ENOENT);

    /* Errors */
    CHECK_EQ(sc5(mount, "none", ROOT_SCRATCH "/mnt/under", "tmpfs", 0, NULL), -ENOTDIR);
    CHECK_EQ(sc5(mount, "none", ROOT_SCRATCH "/mnt", "nosuchfs", 0, NULL), -ENODEV);
    CHECK_EQ(sc5(mount, "none", ROOT_SCRATCH "/nothing", "tmpfs", 0, NULL), -ENOENT);
    {
        char root[32];
        int i;

        CHECK(read_file("/proc/mounts", buf, sizeof(buf)) > 0);
        for (i = 0; buf[i] != ' ' && i < 31; i++)
            root[i] = buf[i];
        root[i] = '\0';
        CHECK_EQ(sc5(mount, root, ROOT_SCRATCH "/mnt", "ext2", 0, NULL), -EBUSY);
    }
    CHECK_EQ(sc1(umount, "/"), -EBUSY);
    rmtree(ROOT_SCRATCH "/mnt");
}

int main(int argc, char **argv, char **envp)
{
    (void) argc;
    (void) argv;
    (void) envp;

    sc2(mkdir, ROOT_SCRATCH, 0755);
    sc2(mkdir, TMP_SCRATCH, 0755);
    links();
    mounts();
    rt_printf("mount: ok\n");
    return 0;
}
