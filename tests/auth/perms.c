/* Permission checks of the filesystems, on ext2, FAT32 and tmpfs */

#include "auth.h"
#include <utime.h>
#include <sys/socket.h>
#include <sys/un.h>

#define FAT "/fat/authtest"

static struct stat st;

static int mode_of(const char *p)
{
    return stat(p, &st) == 0 ? (int) (st.st_mode & 07777) : -1;
}

/* The three classes of users against the bits of a file */
static void test_bits(void)
{
    static const gid_t extra[] = { 3001 };
    int cls, m;

    for (cls = 0; cls < 3; cls++)
        for (m = 0; m < 8; m++) {
            int shift = 6 - 3 * cls;
            /* The bits of the other classes say the opposite */
            int mode = (((~m & 7) * 0111) & ~(7 << shift)) | m << shift;

            put_file("bits", "#!/bin/sh\nexit 0\n", (mode_t) mode, 1000, 3001);
            CHECK(mode_of("bits") == mode && st.st_uid == 1000 && st.st_gid == 3001);
            AS(cls == 0 ? 1000 : 1001, 1001, {
                int fd;

                if (cls == 1)
                    _exit(0);       /* below, with a supplementary group */
                fd = open("bits", O_RDONLY);
                CHECK((fd >= 0) == !!(m & 4) && (fd >= 0 || errno == EACCES));
                fd = open("bits", O_WRONLY);
                CHECK((fd >= 0) == !!(m & 2) && (fd >= 0 || errno == EACCES));
                fd = open("bits", O_RDWR);
                CHECK((fd >= 0) == ((m & 6) == 6));
                CHECK((access("bits", R_OK) == 0) == !!(m & 4));
                CHECK((access("bits", W_OK) == 0) == !!(m & 2));
                CHECK((access("bits", X_OK) == 0) == !!(m & 1));
                CHECK((truncate("bits", 17) == 0) == !!(m & 2));
            });
            if (cls == 1) {
                pid_t p = fork();
                int status;

                if (p == 0) {
                    CHECK(setgroups(1, extra) == 0 && setgid(1001) == 0 && setuid(1001) == 0);
                    CHECK((open("bits", O_RDONLY) >= 0) == !!(m & 4));
                    CHECK((open("bits", O_WRONLY) >= 0) == !!(m & 2));
                    CHECK((access("bits", X_OK) == 0) == !!(m & 1));
                    _exit(0);
                }
                CHECK(waitpid(p, &status, 0) == p && status == 0);
            }
        }
    /* Root doesn't care, but runs only what is a program for somebody */
    put_file("bits", "x", 0, 1000, 1000);
    CHECK(access("bits", R_OK | W_OK) == 0);
    FAILS(access("bits", X_OK), EACCES);
    FAILS(execl("./bits", "bits", (char *) NULL), EACCES);
    CHECK(chmod("bits", 0001) == 0 && access("bits", X_OK) == 0);
    /* A program can be run without being read */
    copy_program("/bin/true", "prog", 0711, 0, 0);
    AS(1000, 1000, FAILS(open("prog", O_RDONLY), EACCES); execl("./prog", "prog", (char *) NULL); _exit(1););
    CHECK(unlink("bits") == 0 && unlink("prog") == 0);
}

static void test_dirs(void)
{
    CHECK(mkdir("d", 0755) == 0 && mkdir("d/in", 0755) == 0);
    put_file("d/in/f", "x", 0666, 0, 0);
    CHECK(chmod("d", 0711) == 0);
    AS(1000, 1000, {
        /* Searching isn't reading */
        CHECK(open("d/in/f", O_RDWR) >= 0);
        FAILS(open("d", O_RDONLY), EACCES);
        FAILS(open("d/new", O_WRONLY | O_CREAT, 0644), EACCES);
        FAILS(mkdir("d/new", 0755), EACCES);
        FAILS(unlink("d/in/f"), EACCES);
        FAILS(rename("d/in/f", "d/in/g"), EACCES);
        FAILS(rmdir("d/in"), EACCES);
        CHECK(chdir("d") == 0);
    });
    CHECK(chmod("d", 0744) == 0);
    AS(1000, 1000, {
        CHECK(open("d", O_RDONLY) >= 0);
        FAILS(open("d/in/f", O_RDONLY), EACCES);
        FAILS(stat("d/in", &st), EACCES);
        FAILS(open("d/nope", O_RDONLY), EACCES);
        FAILS(chdir("d"), EACCES);
    });
    CHECK(chmod("d", 0777) == 0);
    AS(1000, 1000, {
        /* What a name may do depends on the directory, not on the file */
        CHECK(open("d/mine", O_WRONLY | O_CREAT | O_EXCL, 0444) >= 0);
        FAILS(open("d/mine", O_WRONLY), EACCES);
        CHECK(stat("d/mine", &st) == 0 && st.st_uid == 1000 && st.st_gid == 1000);
        CHECK(mkdir("d/sub", 0700) == 0 && rename("d/mine", "d/sub/mine") == 0 && unlink("d/sub/mine") == 0);
        CHECK(rmdir("d/sub") == 0);
        /* A directory of others can't change parent: ".." is part of it */
        CHECK(mkdir("d/sub", 0700) == 0);
        FAILS(rename("d/in", "d/sub/in"), EACCES);
        CHECK(rename("d/in", "d/on") == 0 && rename("d/on", "d/in") == 0 && rmdir("d/sub") == 0);
    });
    /* Sticky */
    CHECK(chmod("d", 01777) == 0);
    put_file("d/root", "x", 0666, 0, 0);
    put_file("d/his", "x", 0666, 1001, 1001);
    AS(1000, 1000, {
        FAILS(unlink("d/root"), EPERM);
        FAILS(rename("d/his", "d/x"), EPERM);
        CHECK(close(open("d/mine", O_WRONLY | O_CREAT | O_EXCL, 0644)) == 0);
        FAILS(rename("d/mine", "d/his"), EPERM);
        FAILS(rmdir("d/in"), EPERM);
        CHECK(unlink("d/mine") == 0);
    });
    AS(1001, 1001, CHECK(unlink("d/his") == 0););
    CHECK(unlink("d/root") == 0);
    /* The owner of the directory cleans it */
    CHECK(chown("d", 1000, 1000) == 0);
    put_file("d/his", "x", 0666, 1001, 1001);
    AS(1000, 1000, CHECK(unlink("d/his") == 0););
    /* Set-group-ID directories pass their group on */
    CHECK(chown("d", 0, 3001) == 0 && chmod("d", 02777) == 0);
    AS(1000, 1000, {
        umask(0);
        CHECK(mkdir("d/sub", 0755) == 0 && mode_of("d/sub") == 02755 && st.st_gid == 3001 && st.st_uid == 1000);
        CHECK(close(open("d/sub/f", O_WRONLY | O_CREAT, 02755)) == 0);
        /* Without being in the group, not its set-group-ID bit */
        CHECK(mode_of("d/sub/f") == 0755 && st.st_gid == 3001);
        CHECK(unlink("d/sub/f") == 0 && rmdir("d/sub") == 0);
    });
    CHECK(unlink("d/in/f") == 0 && rmdir("d/in") == 0 && rmdir("d") == 0);
}

static void test_change(void)
{
    struct utimbuf t = { 1000000000, 1000000000 };
    int fd;

    put_file("f", "hello", 0666, 1000, 1000);
    AS(1001, 1001, {
        FAILS(chmod("f", 0777), EPERM);
        FAILS(chown("f", 1001, -1), EPERM);
        FAILS(chown("f", -1, 1001), EPERM);
        /* Only "now", which writing would do too */
        FAILS(utime("f", &t), EPERM);
        CHECK(utime("f", NULL) == 0);
    });
    CHECK(chmod("f", 0644) == 0);
    AS(1001, 1001, FAILS(utime("f", NULL), EPERM););
    AS(1000, 1000, {
        FAILS(chown("f", 1001, -1), EPERM);
        FAILS(chown("f", -1, 1001), EPERM);
        CHECK(chown("f", 1000, 1000) == 0 && chown("f", -1, -1) == 0);
        CHECK(utime("f", &t) == 0 && stat("f", &st) == 0 && st.st_mtime == 1000000000);
        /* Set-group-ID only for a group one is in */
        CHECK(chmod("f", 06755) == 0 && mode_of("f") == 06755);
        fd = open("f", O_WRONLY);
        CHECK(fd >= 0 && write(fd, "x", 1) == 1 && mode_of("f") == 0755);
        CHECK(chmod("f", 04755) == 0 && ftruncate(fd, 3) == 0 && mode_of("f") == 0755);
        CHECK(chmod("f", 06755) == 0 && chown("f", -1, 1000) == 0 && mode_of("f") == 0755);
        CHECK(fchmod(fd, 0600) == 0 && mode_of("f") == 0600);
    });
    CHECK(chown("f", -1, 3001) == 0);
    AS(1000, 1000, CHECK(chmod("f", 02755) == 0 && mode_of("f") == 0755););
    /* Root keeps the bits when writing, not when giving the file away */
    CHECK(chmod("f", 06755) == 0);
    fd = open("f", O_WRONLY);
    CHECK(fd >= 0 && write(fd, "x", 1) == 1 && mode_of("f") == 06755);
    CHECK(fchown(fd, 1001, -1) == 0 && mode_of("f") == 0755 && st.st_uid == 1001 && st.st_gid == 3001);
    close(fd);
    CHECK(chown("f", 65534, 65534) == 0 && stat("f", &st) == 0 && st.st_uid == 65534 && st.st_gid == 65534);
    CHECK(unlink("f") == 0);
}

/* access() answers for whoever started the program */
static void test_access(void)
{
    put_file("f", "x", 0600, 0, 0);
    CHECK(setresuid(1000, 0, 0) == 0);
    CHECK(open("f", O_RDONLY) >= 0);
    FAILS(access("f", R_OK), EACCES);
    CHECK(access("f", F_OK) == 0);
    CHECK(geteuid() == 0 && setresuid(0, 0, 0) == 0);
    CHECK(access("f", R_OK) == 0 && unlink("f") == 0);
}

static void test_tmp(void)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = "/tmp/authsock" };
    int l, s;

    /* Links in /tmp are followed only if they are of who follows them, or of root */
    put_file("/tmp/secret", "x", 0666, 0, 0);
    unlink("/tmp/trap");
    AS(1001, 1001, CHECK(symlink("/tmp/secret", "/tmp/trap") == 0); CHECK(open("/tmp/trap", O_RDONLY) >= 0););
    FAILS(open("/tmp/trap", O_WRONLY), EACCES);
    AS(1000, 1000, FAILS(open("/tmp/trap", O_RDONLY), EACCES); CHECK(lstat("/tmp/trap", &st) == 0););
    CHECK(lchown("/tmp/trap", 0, 0) == 0 && lstat("/tmp/trap", &st) == 0 && st.st_uid == 0);
    AS(1000, 1000, CHECK(open("/tmp/trap", O_RDONLY) >= 0););
    CHECK(unlink("/tmp/trap") == 0);

    /* Hard links to files of others */
    AS(1000, 1000, CHECK(link("/tmp/secret", "/tmp/l") == 0); FAILS(unlink("/tmp/l"), EPERM););
    CHECK(unlink("/tmp/l") == 0 && chmod("/tmp/secret", 0644) == 0);
    AS(1000, 1000, FAILS(link("/tmp/secret", "/tmp/l"), EPERM););
    CHECK(unlink("/tmp/secret") == 0);

    /* Connecting is writing to the socket */
    unlink(a.sun_path);
    l = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(l >= 0 && bind(l, (struct sockaddr *) &a, sizeof(a)) == 0 && listen(l, 5) == 0);
    CHECK(chmod(a.sun_path, 0600) == 0);
    AS(1000, 1000, {
        s = socket(AF_UNIX, SOCK_STREAM, 0);
        FAILS(connect(s, (struct sockaddr *) &a, sizeof(a)), EACCES);
    });
    CHECK(chmod(a.sun_path, 0666) == 0);
    AS(1000, 1000, {
        s = socket(AF_UNIX, SOCK_STREAM, 0);
        CHECK(connect(s, (struct sockaddr *) &a, sizeof(a)) == 0);
    });
    close(l);
    unlink(a.sun_path);
}

int main(void)
{
    static const char *const dirs[] = { "/authtest", FAT, "/tmp/authtest" };

    umask(022);
    for (int i = 0; i < 3; i++) {
        char cmd[64];

        snprintf(cmd, sizeof(cmd), "rm -rf %s", dirs[i]);
        CHECK(sh(cmd) == 0);
        CHECK(mkdir(dirs[i], 0755) == 0 && chdir(dirs[i]) == 0);
        test_bits();
        test_dirs();
        test_change();
        test_access();
        CHECK(chdir("/") == 0 && rmdir(dirs[i]) == 0);
    }
    /* What FAT32 can't write down */
    put_file("/fat/authbig", "x", 0640, 4094, 4094);
    FAILS(chown("/fat/authbig", 4095, -1), EOVERFLOW);
    FAILS(chown("/fat/authbig", -1, 100000), EOVERFLOW);
    CHECK(stat("/fat/authbig", &st) == 0 && st.st_uid == 4094 && st.st_gid == 4094 && (st.st_mode & 07777) == 0640);
    AS(5000, 5000, FAILS(open("/fat/authbig", O_RDONLY), EACCES););
    CHECK(unlink("/fat/authbig") == 0);
    CHECK(chown("/fat", 0, 0) == 0 && chmod("/fat", 0755) == 0);
    FAILS(chmod("/fat", 0777), EPERM);
    /* ext2 has 32 bits for them */
    put_file("/authbig", "x", 0640, 100000, 0x7FFFFFF0);
    CHECK(stat("/authbig", &st) == 0 && st.st_uid == 100000 && st.st_gid == 0x7FFFFFF0);
    CHECK(unlink("/authbig") == 0);
    test_tmp();
    return 0;
}
