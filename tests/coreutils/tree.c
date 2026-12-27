/* mkdir, rmdir, touch, cp, mv, rm (on tmpfs /tmp and on the FAT32 partition) */

#include "cut.h"
#include <time.h>
#include <utime.h>

#define D "/tmp/cut"
#define F "/fat/cut"       /* on the FAT32 partition: mv across file systems */

static time_t mtime_of(const char *p)
{
    struct stat st;

    return stat(p, &st) == 0 ? st.st_mtime : -1;
}

static void mkdir_rmdir(void)
{
    struct stat st;

    OUT("", 0, NULL, B("mkdir"), D "/d1");
    CHECK(is_dir(D "/d1"), "mkdir");
    ERR("mkdir: " D "/d1: File exists", 1, NULL, B("mkdir"), D "/d1");
    ERR("No such file", 1, NULL, B("mkdir"), D "/x/y");
    OUT("", 0, NULL, B("mkdir"), "-p", D "/p/q/r");
    CHECK(is_dir(D "/p/q/r"), "mkdir -p");
    OUT("", 0, NULL, B("mkdir"), "-p", D "/p/q/r", D "/p//q2/");
    CHECK(is_dir(D "/p/q2"), "mkdir -p existing + slashes");
    OUT("mkdir: created directory '" D "/v'\n", 0, NULL, B("mkdir"), "-v", D "/v");
    OUT("", 0, NULL, B("mkdir"), "-m", "700", D "/m");
    CHECK(stat(D "/m", &st) == 0 && (st.st_mode & 07777) == 0700, "mkdir -m 700: %o", st.st_mode);
    OUT("", 0, NULL, B("mkdir"), "-m", "u=rwx,g=rx,o=", D "/m2");
    CHECK(stat(D "/m2", &st) == 0 && (st.st_mode & 07777) == 0750, "mkdir -m symbolic: %o", st.st_mode);
    ERR("invalid mode", 1, NULL, B("mkdir"), "-m", "99", D "/m3");
    ERR("usage", 1, NULL, B("mkdir"));
    prog_write_file(D "/file", "f");
    ERR("Not a directory", 1, NULL, B("mkdir"), "-p", D "/file/sub");

    OUT("", 0, NULL, B("rmdir"), D "/d1");
    CHECK(!exists(D "/d1"), "rmdir");
    ERR("Directory not empty", 1, NULL, B("rmdir"), D "/p");
    ERR("No such file", 1, NULL, B("rmdir"), D "/d1");
    ERR("Not a directory", 1, NULL, B("rmdir"), D "/file");
    chdir(D);
    ERR("rmdir: p: Directory not empty", 1, NULL, B("rmdir"), "-p", "p/q/r/");
    CHECK(!exists(D "/p/q/r") && !exists(D "/p/q") && is_dir(D "/p"), "rmdir -p stops at a non-empty parent");
    OUT("", 0, NULL, B("rmdir"), "p/q2", "p");
    CHECK(!exists(D "/p"), "rmdir several");
    chdir("/");
    ERR("usage", 1, NULL, B("rmdir"));
}

static void touch(void)
{
    struct stat st;
    time_t now = time(NULL);

    OUT("", 0, NULL, B("touch"), D "/t1");
    CHECK(stat(D "/t1", &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0, "touch creates");
    CHECK(st.st_mtime >= now - 5 && st.st_mtime <= now + 5, "touch time %ld vs %ld", (long) st.st_mtime, (long) now);
    OUT("", 0, NULL, B("touch"), "-c", D "/t2");
    CHECK(!exists(D "/t2"), "touch -c");
    OUT("", 0, NULL, B("touch"), "-d", "2001-02-03 04:05:06", D "/t1");
    CHECK(mtime_of(D "/t1") == 981173106, "touch -d: %ld", (long) mtime_of(D "/t1"));
    OUT("", 0, NULL, B("touch"), "-t", "200102030405.07", D "/t1");
    CHECK(mtime_of(D "/t1") == 981173107, "touch -t: %ld", (long) mtime_of(D "/t1"));
    OUT("", 0, NULL, B("touch"), "-t", "0102030405", D "/t1");
    CHECK(mtime_of(D "/t1") == 981173100, "touch -t YYMMDDhhmm: %ld", (long) mtime_of(D "/t1"));
    OUT("", 0, NULL, B("touch"), "-m", "-d", "@1000", D "/t1");
    CHECK(mtime_of(D "/t1") == 1000, "touch -m");
    OUT("", 0, NULL, B("touch"), "-a", "-d", "@2000", D "/t1");
    CHECK(stat(D "/t1", &st) == 0 && st.st_atime == 2000 && st.st_mtime == 1000, "touch -a: %ld %ld",
          (long) st.st_atime, (long) st.st_mtime);
    OUT("", 0, NULL, B("touch"), "-r", D "/t1", D "/t3");
    CHECK(mtime_of(D "/t3") == 1000, "touch -r");
    OUT("", 0, NULL, B("touch"), D "/t1");
    CHECK(mtime_of(D "/t1") >= now - 5, "touch existing updates the time");
    prog_write_file(D "/t4", "keep");
    OUT("", 0, NULL, B("touch"), D "/t4");
    CHECK(file_is(D "/t4", "keep"), "touch keeps contents");
    ERR("invalid date", 1, NULL, B("touch"), "-d", "garbage", D "/t1");
    ERR("invalid date", 1, NULL, B("touch"), "-t", "12", D "/t1");
    ERR("No such file", 1, NULL, B("touch"), D "/nodir/x");
    ERR("usage", 1, NULL, B("touch"));
}

static void cp(void)
{
    struct stat st;

    fixture_dir(D "/c");
    prog_write_file(D "/c/a", "alpha\n");
    prog_write_file(D "/c/e", "");
    OUT("", 0, NULL, B("cp"), D "/c/a", D "/c/b");
    CHECK(file_is(D "/c/b", "alpha\n"), "cp file");
    OUT("", 0, NULL, B("cp"), D "/c/e", D "/c/e2");
    CHECK(file_is(D "/c/e2", ""), "cp empty file");
    mkdir(D "/c/dir", 0755);
    OUT("", 0, NULL, B("cp"), D "/c/a", D "/c/dir");
    CHECK(file_is(D "/c/dir/a", "alpha\n"), "cp into dir");
    OUT("", 0, NULL, B("cp"), D "/c/a", D "/c/b", D "/c/dir/");
    CHECK(file_is(D "/c/dir/b", "alpha\n"), "cp several into dir");
    prog_write_file(D "/c/b", "beta\n");
    OUT("", 0, NULL, B("cp"), D "/c/b", D "/c/a");
    CHECK(file_is(D "/c/a", "beta\n"), "cp overwrites (truncating)");
    prog_write_file(D "/c/a", "alpha\n");
    OUT("", 0, NULL, B("cp"), "-n", D "/c/b", D "/c/a");
    CHECK(file_is(D "/c/a", "alpha\n"), "cp -n");
    OUT("", 0, "n\n", B("cp"), "-i", D "/c/b", D "/c/a");
    CHECK(file_is(D "/c/a", "alpha\n"), "cp -i answered n");
    ERR("overwrite", 0, "y\n", B("cp"), "-i", D "/c/b", D "/c/a");
    CHECK(file_is(D "/c/a", "beta\n"), "cp -i answered y");
    OUT("'" D "/c/e' -> '" D "/c/e3'\n", 0, NULL, B("cp"), "-v", D "/c/e", D "/c/e3");
    ERR("same file", 1, NULL, B("cp"), D "/c/a", D "/c/a");
    ERR("same file", 1, NULL, B("cp"), D "/c/a", D "/c/../c/a");
    ERR("No such file", 1, NULL, B("cp"), D "/c/nope", D "/c/x");
    ERR("is a directory", 1, NULL, B("cp"), D "/c/dir", D "/c/dir2");
    ERR("Not a directory", 1, NULL, B("cp"), D "/c/a", D "/c/b", D "/c/e");
    ERR("missing destination", 1, NULL, B("cp"), D "/c/a");
    ERR("usage", 1, NULL, B("cp"));

    /* -p keeps mode and times */
    chmod(D "/c/e", 0600);
    utime(D "/c/e", &(struct utimbuf){ 5000, 6000 });
    OUT("", 0, NULL, B("cp"), "-p", D "/c/e", D "/c/p");
    CHECK(stat(D "/c/p", &st) == 0 && st.st_mtime == 6000 && (st.st_mode & 0777) == 0600,
          "cp -p: mtime %ld mode %o", (long) st.st_mtime, st.st_mode);

    /* Recursive */
    mkdir(D "/c/dir/sub", 0755);
    prog_write_file(D "/c/dir/sub/deep", "deep\n");
    OUT("", 0, NULL, B("cp"), "-R", D "/c/dir", D "/c/copy");
    CHECK(file_is(D "/c/copy/a", "alpha\n") && file_is(D "/c/copy/sub/deep", "deep\n"), "cp -R new dir");
    OUT("", 0, NULL, B("cp"), "-r", D "/c/dir", D "/c/copy");
    CHECK(file_is(D "/c/copy/dir/sub/deep", "deep\n"), "cp -r into existing dir");
    ERR("into itself", 1, NULL, B("cp"), "-R", D "/c/dir", D "/c/dir/sub/x");
    OUT("'" D "/c/dir/sub' -> '" D "/c/v'\n'" D "/c/dir/sub/deep' -> '" D "/c/v/deep'\n", 0, NULL,
        B("cp"), "-Rv", D "/c/dir/sub", D "/c/v");
    if (symlink("a", D "/c/lnk") == 0) {
        char buf[64];
        ssize_t n;
        OUT("", 0, NULL, B("cp"), D "/c/lnk", D "/c/fromlnk");
        CHECK(lstat(D "/c/fromlnk", &st) == 0 && S_ISREG(st.st_mode), "cp follows links by default");
        OUT("", 0, NULL, B("cp"), "-R", D "/c/lnk", D "/c/lnk2");
        n = readlink(D "/c/lnk2", buf, sizeof buf);
        CHECK(n == 1 && buf[0] == 'a', "cp -R copies the link itself");
    }
}

static void mv(void)
{
    fixture_dir(D "/m");
    prog_write_file(D "/m/a", "A\n");
    prog_write_file(D "/m/b", "B\n");
    mkdir(D "/m/dir", 0755);
    OUT("", 0, NULL, B("mv"), D "/m/a", D "/m/c");
    CHECK(!exists(D "/m/a") && file_is(D "/m/c", "A\n"), "mv rename");
    OUT("", 0, NULL, B("mv"), D "/m/c", D "/m/b");
    CHECK(!exists(D "/m/c") && file_is(D "/m/b", "A\n"), "mv over an existing file");
    OUT("", 0, NULL, B("mv"), D "/m/b", D "/m/dir");
    CHECK(file_is(D "/m/dir/b", "A\n"), "mv into dir");
    prog_write_file(D "/m/x", "X\n");
    prog_write_file(D "/m/y", "Y\n");
    OUT("", 0, NULL, B("mv"), "-n", D "/m/x", D "/m/y");
    CHECK(file_is(D "/m/y", "Y\n") && exists(D "/m/x"), "mv -n");
    OUT("", 0, "n\n", B("mv"), "-i", D "/m/x", D "/m/y");
    CHECK(file_is(D "/m/y", "Y\n"), "mv -i n");
    OUT("renamed '" D "/m/x' -> '" D "/m/y'\n", 0, NULL, B("mv"), "-v", D "/m/x", D "/m/y");
    CHECK(file_is(D "/m/y", "X\n"), "mv -v");
    OUT("", 0, NULL, B("mv"), D "/m/dir", D "/m/dir2");
    CHECK(is_dir(D "/m/dir2") && file_is(D "/m/dir2/b", "A\n"), "mv dir");
    ERR("subdirectory of itself", 1, NULL, B("mv"), D "/m/dir2", D "/m/dir2/in");
    ERR("No such file", 1, NULL, B("mv"), D "/m/nope", D "/m/z");
    ERR("same file", 1, NULL, B("mv"), D "/m/y", D "/m/y");
    ERR("usage", 1, NULL, B("mv"), D "/m/y");

    /* Across file systems (tmpfs -> FAT32): copy + remove */
    remove_tree(F);
    mkdir(F, 0755);
    OUT("", 0, NULL, B("mv"), D "/m/y", F "/y");
    CHECK(!exists(D "/m/y") && file_is(F "/y", "X\n"), "mv file across file systems");
    OUT("", 0, NULL, B("mv"), D "/m/dir2", F);
    CHECK(!exists(D "/m/dir2") && file_is(F "/dir2/b", "A\n"), "mv dir across file systems");
    OUT("", 0, NULL, B("mv"), F "/dir2", D "/m/back");
    CHECK(!exists(F "/dir2") && file_is(D "/m/back/b", "A\n"), "mv dir back to tmpfs");
    remove_tree(F);
}

static void rm(void)
{
    fixture_dir(D "/r");
    prog_write_file(D "/r/a", "a");
    mkdir(D "/r/d", 0755);
    mkdir(D "/r/e", 0755);
    prog_write_file(D "/r/d/f", "f");
    mkdir(D "/r/d/g", 0755);
    prog_write_file(D "/r/d/g/h", "h");

    OUT("", 0, NULL, B("rm"), D "/r/a");
    CHECK(!exists(D "/r/a"), "rm file");
    ERR("rm: " D "/r/a: No such file or directory", 1, NULL, B("rm"), D "/r/a");
    OUT("", 0, NULL, B("rm"), "-f", D "/r/a");
    OUT("", 0, NULL, B("rm"), "-f");
    ERR("Is a directory", 1, NULL, B("rm"), D "/r/e");
    OUT("", 0, NULL, B("rm"), "-d", D "/r/e");
    CHECK(!exists(D "/r/e"), "rm -d");
    ERR("Directory not empty", 1, NULL, B("rm"), "-d", D "/r/d");
    ERR("refusing", 1, NULL, B("rm"), "-rf", D "/r/d/.");
    ERR("refusing", 1, NULL, B("rm"), "-rf", D "/r/d/g/..");
    CHECK(is_dir(D "/r/d"), "rm refuses . and ..");
    prog_write_file(D "/r/i", "i");
    OUT("", 0, "n\n", B("rm"), "-i", D "/r/i");
    CHECK(exists(D "/r/i"), "rm -i n");
    ERR("remove '" D "/r/i'?", 0, "y\n", B("rm"), "-i", D "/r/i");
    CHECK(!exists(D "/r/i"), "rm -i y");
    OUT("removed '" D "/r/d/f'\nremoved '" D "/r/d/g/h'\nremoved directory '" D "/r/d/g'\n"
        "removed directory '" D "/r/d'\n", 0, NULL, B("rm"), "-rv", D "/r/d");
    CHECK(!exists(D "/r/d"), "rm -r");
    ERR("usage", 1, NULL, B("rm"));
    ERR("usage", 1, NULL, B("rm"), "-z", "x");
    if (symlink("/tmp/cut/r", D "/r/l") == 0) {
        OUT("", 0, NULL, B("rm"), D "/r/l");
        CHECK(!exists(D "/r/l") && is_dir(D "/r"), "rm removes the link, not the target");
    }
}

int main(void)
{
    fixture_dir(D);
    mkdir_rmdir();
    touch();
    cp();
    mv();
    rm();
    chdir("/");
    remove_tree(D);
    return prog_done("tree");
}
