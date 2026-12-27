/* openat and the other calls relative to a directory, futimens */

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
#include "t.h"

#define FAILS(call, e) CHECK((call) == -1 && errno == (e), #call " should fail with " #e)
#define OK(call) CHECK((call) == 0, #call)

int main(void)
{
    char dir[] = "/tmp/at.XXXXXX", moved[64], buf[64];
    struct timespec ts[2] = { { 1000, 0 }, { 2000, 0 } };
    struct timeval tv[2] = { { 3000, 0 }, { 4000, 0 } };
    struct stat st, st2;
    struct dirent *e;
    int d, d2, fd, n = 0;
    DIR *dp;

    CHECK(mkdtemp(dir), "mkdtemp");
    d = open(dir, O_RDONLY | O_DIRECTORY);
    CHECK(d >= 0, "open %s", dir);

    /* Nothing depends on the current directory, nor on the name of the open one */
    OK(chdir("/"));
    snprintf(moved, sizeof moved, "%s.moved", dir);
    OK(rename(dir, moved));

    fd = openat(d, "file", O_RDWR | O_CREAT | O_EXCL, 0640);
    CHECK(fd >= 0, "openat");
    CHECK(write(fd, "hello", 5) == 5, "write");
    OK(fstatat(d, "file", &st, 0));
    OK(fstat(fd, &st2));
    CHECK(st.st_ino == st2.st_ino && st.st_size == 5, "fstatat finds the file");
    OK(mkdirat(d, "sub", 0755));
    d2 = openat(d, "sub", O_RDONLY | O_DIRECTORY);
    CHECK(d2 >= 0, "openat sub");
    OK(renameat(d, "file", d2, "renamed"));
    FAILS(faccessat(d, "file", F_OK, 0), ENOENT);
    OK(faccessat(d, "sub/renamed", R_OK, 0));
    OK(faccessat(d2, "../sub/renamed", R_OK, 0));
    OK(fchmodat(d2, "renamed", 0600, 0));
    OK(fchownat(d2, "renamed", getuid(), getgid(), 0));
    OK(symlinkat("renamed", d2, "link"));
    CHECK(readlinkat(d2, "link", buf, sizeof buf) == 7 && !memcmp(buf, "renamed", 7), "readlinkat");
    OK(fstatat(d2, "link", &st, AT_SYMLINK_NOFOLLOW));
    CHECK(S_ISLNK(st.st_mode), "the link itself");
    OK(fstatat(d2, "link", &st, 0));
    CHECK(S_ISREG(st.st_mode) && (st.st_mode & 07777) == 0600, "what it leads to");
    OK(linkat(d2, "renamed", d, "hard", 0));
    OK(fstatat(d, "hard", &st, 0));
    CHECK(st.st_ino == st2.st_ino && st.st_nlink == 2, "linkat");

    OK(futimens(fd, ts));
    OK(fstat(fd, &st));
    CHECK(st.st_mtime == 2000, "futimens: %ld", (long) st.st_mtime);
    OK(futimes(fd, tv));
    OK(fstat(fd, &st));
    CHECK(st.st_mtime == 4000, "futimes: %ld", (long) st.st_mtime);
    OK(utimensat(d, "hard", ts, 0));
    OK(fstat(fd, &st));
    CHECK(st.st_mtime == 2000, "utimensat: %ld", (long) st.st_mtime);

    dp = fdopendir(d);
    CHECK(dp, "fdopendir");
    while (dp && (e = readdir(dp)))
        n++;
    CHECK(n == 4, "%d entries", n);

    FAILS(openat(d, "", O_RDONLY), ENOENT);
    FAILS(openat(99, "file", O_RDONLY), EBADF);
    FAILS(openat(fd, "file", O_RDONLY), ENOTDIR);
    FAILS(unlinkat(d, "sub", AT_REMOVEDIR), ENOTEMPTY);
    FAILS(futimens(99, ts), EBADF);
    CHECK((n = openat(99, "/dev/null", O_RDONLY)) >= 0, "an absolute path ignores the descriptor");
    close(n);

    OK(unlinkat(d2, "link", 0));
    OK(unlinkat(d2, "renamed", 0));
    OK(unlinkat(d, "hard", 0));
    OK(unlinkat(d, "sub", AT_REMOVEDIR));
    close(fd);
    close(d2);
    if (dp)
        closedir(dp);
    OK(rmdir(moved));
    return t_done("at");
}
