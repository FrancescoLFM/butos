/* chmod, chown, chgrp, stat, ln, realpath, readlink, mktemp */

#include "cut.h"
#include <utime.h>

#define D "/tmp/cua"

static unsigned mode_of(const char *p)
{
    struct stat st;

    return stat(p, &st) == 0 ? (unsigned) (st.st_mode & 07777) : 0xffff;
}

static void chmod_(void)
{
    prog_write_file(D "/f", "f");
    OUT("", 0, NULL, B("chmod"), "600", D "/f");
    CHECK(mode_of(D "/f") == 0600, "chmod 600: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "u+x,g+r", D "/f");
    CHECK(mode_of(D "/f") == 0740, "chmod u+x,g+r: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "a=r", D "/f");
    CHECK(mode_of(D "/f") == 0444, "chmod a=r: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "u+w,go-r", D "/f");
    CHECK(mode_of(D "/f") == 0600, "chmod u+w,go-r: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "g=u", D "/f");
    CHECK(mode_of(D "/f") == 0660, "chmod g=u: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "-w", D "/f");
    CHECK(mode_of(D "/f") == 0440 || mode_of(D "/f") == 0460, "chmod -w (umask): %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "4755", D "/f");
    CHECK(mode_of(D "/f") == 04755, "chmod 4755: %o", mode_of(D "/f"));
    OUT("", 0, NULL, B("chmod"), "a-s,o-x", D "/f");
    CHECK(mode_of(D "/f") == 0754, "chmod a-s,o-x: %o", mode_of(D "/f"));
    mkdir(D "/d", 0755);
    prog_write_file(D "/d/x", "x");
    chmod(D "/d/x", 0600);
    OUT("", 0, NULL, B("chmod"), "-R", "a+rX", D "/d");
    CHECK(mode_of(D "/d") == 0755 && mode_of(D "/d/x") == 0644, "chmod -R a+rX: %o %o",
          mode_of(D "/d"), mode_of(D "/d/x"));
    OUT("mode of '" D "/f' changed to 0700\n", 0, NULL, B("chmod"), "-v", "700", D "/f");
    ERR("invalid mode", 1, NULL, B("chmod"), "u+q", D "/f");
    ERR("invalid mode", 1, NULL, B("chmod"), "8", D "/f");
    ERR("No such file", 1, NULL, B("chmod"), "644", D "/nope");
    OUT("", 1, NULL, B("chmod"), "-f", "644", D "/nope");
    ERR("usage", 1, NULL, B("chmod"), "644");
}

static void chown_(void)
{
    OUT("", 0, NULL, B("chown"), "root", D "/f");
    OUT("", 0, NULL, B("chown"), "0:0", D "/f");
    OUT("", 0, NULL, B("chown"), "root:root", D "/f");
    OUT("", 0, NULL, B("chown"), ":0", D "/f");
    OUT("", 0, NULL, B("chown"), "-R", "0", D "/d");
    OUT("", 0, NULL, B("chgrp"), "root", D "/f");
    OUT("", 0, NULL, B("chgrp"), "0", D "/f");
    ERR("invalid user", 1, NULL, B("chown"), "nosuchuser", D "/f");
    ERR("invalid group", 1, NULL, B("chgrp"), "nosuchgroup", D "/f");
    ERR("No such file", 1, NULL, B("chown"), "0", D "/nope");
    ERR("usage", 1, NULL, B("chown"), "0");
}

static void stat_(void)
{
    char *s;

    prog_write_file(D "/s", "hello");
    chmod(D "/s", 0640);
    utime(D "/s", &(struct utimbuf){ 1000000000, 1000000000 });
    OUT("5 " D "/s regular file 640 -rw-r----- root 0\n", 0, NULL, B("stat"), "-c", "%s %n %F %a %A %U %g", D "/s");
    OUT("2001-09-09 01:46:40.000000000 +0000 1000000000\n", 0, NULL, B("stat"), "-c", "%y %Y", D "/s");
    OUT("directory\n", 0, NULL, B("stat"), "-c", "%F", D "/d");
    OUT("character special file\n", 0, NULL, B("stat"), "-c", "%F", "/dev/null");
    OUT("100%\t1\n", 0, NULL, B("stat"), "-c", "100%%\\t%h", D "/s");
    OUT("5\n5\n", 0, NULL, B("stat"), "-c", "%s", D "/s", D "/s");
    s = RUN(NULL, NULL, B("stat"), D "/s");
    CHECK(s && strncmp(s, "  File: " D "/s\n  Size: 5", 8 + strlen(D "/s\n  Size: 5")) == 0 &&
          strstr(s, "Access: (0640/-rw-r-----)") && strstr(s, "Modify: 2001-09-09 01:46:40"),
          "stat default: [%s]", s);
    free(s);
    s = RUN(NULL, NULL, B("stat"), "-t", D "/s");
    CHECK(s && strncmp(s, D "/s 5 ", strlen(D "/s 5 ")) == 0, "stat -t: [%s]", s);
    free(s);
    ERR("stat: " D "/nope: No such file or directory", 1, NULL, B("stat"), D "/nope");
    ERR("missing operand", 1, NULL, B("stat"));
}

static void links(void)
{
    struct stat a, b;
    char *s;

    prog_write_file(D "/t", "target\n");
    OUT("", 0, NULL, B("ln"), "-s", "t", D "/sl");
    OUT("t\n", 0, NULL, B("readlink"), D "/sl");
    CHECK(file_is(D "/sl", "target\n"), "symlink reads the target");
    OUT("", 0, NULL, B("ln"), D "/t", D "/hl");
    CHECK(stat(D "/t", &a) == 0 && stat(D "/hl", &b) == 0 && a.st_ino == b.st_ino && a.st_nlink == 2,
          "hard link: nlink %u", (unsigned) a.st_nlink);
    OUT("2\n", 0, NULL, B("stat"), "-c", "%h", D "/t");
    ERR("File exists", 1, NULL, B("ln"), "-s", "t", D "/sl");
    OUT("", 0, NULL, B("ln"), "-sf", "s", D "/sl");
    OUT("s\n", 0, NULL, B("readlink"), D "/sl");
    mkdir(D "/ld", 0755);
    OUT("'" D "/ld/t' -> '" D "/t'\n", 0, NULL, B("ln"), "-v", D "/t", D "/ld");
    chdir(D "/ld");
    OUT("", 0, NULL, B("ln"), "-s", "../s");
    CHECK(lstat(D "/ld/s", &a) == 0 && S_ISLNK(a.st_mode), "ln -s without target");
    chdir("/");
    ERR("No such file", 1, NULL, B("ln"), D "/nope", D "/x");
    /* FAT has no links */
    remove_tree("/root/cua");
    mkdir("/root/cua", 0755);
    prog_write_file("/root/cua/f", "f");
    ERR("Operation not permitted", 1, NULL, B("ln"), "/root/cua/f", "/root/cua/g");
    ERR("Operation not permitted", 1, NULL, B("ln"), "-s", "f", "/root/cua/g");
    remove_tree("/root/cua");
    ERR("usage", 1, NULL, B("ln"));

    /* realpath / readlink -f */
    OUT(D "/t\n", 0, NULL, B("realpath"), D "/d/../t");
    ERR("Not a directory", 1, NULL, B("realpath"), D "/hl/../t");
    OUT(D "/s\n", 0, NULL, B("realpath"), D "/sl");
    OUT(D "/missing\n", 0, NULL, B("realpath"), D "/missing");
    ERR("No such file", 1, NULL, B("realpath"), "-e", D "/missing");
    ERR("No such file", 1, NULL, B("realpath"), D "/no/such");
    OUT(D "/sl\n", 0, NULL, B("realpath"), "-s", D "/./d/../sl");
    OUT("/a/c\n", 0, NULL, B("realpath"), "-m", "/a/b/../c");
    chdir(D);
    OUT(D "/t\n" D "/d\n", 0, NULL, B("realpath"), "t", "d/");
    chdir("/");
    OUT("/\n", 0, NULL, B("realpath"), "/../..");
    OUT(D "/s\n", 0, NULL, B("readlink"), "-f", D "/sl");
    OUT(D "/t\n", 0, NULL, B("readlink"), "-f", D "/t");
    OUT("", 1, NULL, B("readlink"), D "/t");
    OUT("s", 0, NULL, B("readlink"), "-n", D "/sl");
    if (symlink("loop2", D "/loop1") == 0 && symlink("loop1", D "/loop2") == 0)
        ERR(NULL, 1, NULL, B("realpath"), D "/loop1");
    s = RUN(NULL, NULL, B("realpath"), "/tmp");
    CHECK(s && strcmp(s, "/tmp\n") == 0, "realpath /tmp: [%s]", s);
    free(s);
}

static void mktemp_(void)
{
    char *s;
    int st = -1;
    struct stat sb;
    size_t n;

    s = RUN(&st, NULL, B("mktemp"));
    n = s ? strlen(s) : 0;
    CHECK(st == 0 && n == strlen("/tmp/tmp.XXXXXXXXXX\n") && strncmp(s, "/tmp/tmp.", 9) == 0, "mktemp: [%s]", s);
    if (n > 1) {
        s[n - 1] = '\0';
        CHECK(stat(s, &sb) == 0 && S_ISREG(sb.st_mode) && (sb.st_mode & 0777) == 0600, "mktemp file");
        unlink(s);
    }
    free(s);
    s = RUN(&st, NULL, B("mktemp"), "-d");
    n = s ? strlen(s) : 0;
    if (n > 1) {
        s[n - 1] = '\0';
        CHECK(st == 0 && is_dir(s), "mktemp -d: %s", s);
        rmdir(s);
    }
    free(s);
    s = RUN(&st, NULL, B("mktemp"), D "/fooXXXXXX");
    CHECK(st == 0 && s && strncmp(s, D "/foo", strlen(D "/foo")) == 0 && strlen(s) == strlen(D "/fooXXXXXX\n"),
          "mktemp template: [%s]", s);
    free(s);
    s = RUN(&st, NULL, B("mktemp"), "-p", D, "barXXX");
    CHECK(st == 0 && s && strncmp(s, D "/bar", strlen(D "/bar")) == 0, "mktemp -p: [%s]", s);
    free(s);
    s = RUN(&st, NULL, B("mktemp"), "-u", D "/uXXXXX");
    n = s ? strlen(s) : 0;
    if (n > 1) {
        s[n - 1] = '\0';
        CHECK(st == 0 && !exists(s), "mktemp -u doesn't create");
    }
    free(s);
    ERR("too few X", 1, NULL, B("mktemp"), D "/aXX");
    OUT("", 1, NULL, B("mktemp"), "-q", D "/aXX");
    ERR("No such file", 1, NULL, B("mktemp"), "/nodir/xXXXXXX");
}

int main(void)
{
    fixture_dir(D);
    chmod_();
    chown_();
    stat_();
    links();
    mktemp_();
    chdir("/");
    remove_tree(D);
    return prog_done("attrs");
}
