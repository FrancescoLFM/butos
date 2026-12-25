/* ls: sorting, -a/-A, -d, -F/-p, -R, -1/-C, long format, -h, -i, -s, links */

#include "cut.h"

#define D "/tmp/cul"

static void setup(void)
{
    char big[2048];

    fixture_dir(D);
    memset(big, 'x', sizeof big);
    big[sizeof big - 1] = '\0';
    prog_write_file(D "/b.txt", "12345");
    memset(big, 'a', 100);
    big[100] = '\0';
    prog_write_file(D "/a.txt", big);
    prog_write_file(D "/.hidden", "h");
    prog_write_file(D "/exe", "#!/bin/sh\n");
    mkdir(D "/sub", 0755);
    prog_write_file(D "/sub/c.txt", "c");
    chmod(D "/exe", 0755);
    chmod(D "/a.txt", 0644);
    chmod(D "/b.txt", 0644);
}

/* Output of a command (or "" if it fails to run) */
static char *out_of(char *const argv[])
{
    char *s = run_out(NULL, NULL, argv);
    return s ? s : strdup("");
}

#define OUTOF(...) out_of((char *const[]){ __VA_ARGS__, NULL })

int main(void)
{
    char *s;

    setup();
    OUT("a.txt\nb.txt\nexe\nsub\n", 0, NULL, B("ls"), D);
    OUT("a.txt\nb.txt\nexe\nsub\n", 0, NULL, B("ls"), "-1", D);
    OUT("sub\nexe\nb.txt\na.txt\n", 0, NULL, B("ls"), "-r", D);
    OUT(".hidden\na.txt\nb.txt\nexe\nsub\n", 0, NULL, B("ls"), "-A", D);
    s = OUTOF(B("ls"), "-a", D);
    CHECK(strstr(s, ".hidden\n") && strstr(s, "a.txt\n") && strncmp(s, ".", 1) == 0, "ls -a: [%s]", s);
    free(s);
    OUT("a.txt\nb.txt\nexe*\nsub/\n", 0, NULL, B("ls"), "-F", D);
    OUT("a.txt\nb.txt\nexe\nsub/\n", 0, NULL, B("ls"), "-p", D);
    OUT(D "\n", 0, NULL, B("ls"), "-d", D);
    OUT(D "/\n", 0, NULL, B("ls"), "-dF", D);
    OUT("c.txt\n", 0, NULL, B("ls"), D "/sub");
    OUT(D "/a.txt\n\n" D "/sub:\nc.txt\n", 0, NULL, B("ls"), D "/sub", D "/a.txt");
    OUT(D ":\na.txt\nb.txt\nexe\nsub\n\n" D "/sub:\nc.txt\n", 0, NULL, B("ls"), "-R", D);
    OUT(D "/a.txt\n" D "/exe\n" D "/b.txt\n", 0, NULL, B("ls"), "-S", D "/b.txt", D "/a.txt", D "/exe");
    OUT(D "/b.txt\n" D "/exe\n" D "/a.txt\n", 0, NULL, B("ls"), "-Sr", D "/b.txt", D "/a.txt", D "/exe");

    /* Times (utime) */
    OUT("", 0, NULL, B("touch"), "-d", "2020-01-02 03:04:05", D "/a.txt");
    OUT("", 0, NULL, B("touch"), "-d", "2021-06-01 00:00", D "/b.txt");
    OUT(D "/b.txt\n" D "/a.txt\n", 0, NULL, B("ls"), "-t", D "/a.txt", D "/b.txt");
    OUT(D "/a.txt\n" D "/b.txt\n", 0, NULL, B("ls"), "-tr", D "/a.txt", D "/b.txt");

    /* Long format */
    OUT("-rw-r--r-- 1 root root 100 Jan  2  2020 " D "/a.txt\n", 0, NULL, B("ls"), "-l", D "/a.txt");
    OUT("-rw-r--r-- 1 0 0 100 Jan  2  2020 " D "/a.txt\n", 0, NULL, B("ls"), "-n", D "/a.txt");
    OUT("-rw-r--r-- 1 root root   5 Jun  1  2021 " D "/b.txt\n"
        "-rw-r--r-- 1 root root 100 Jan  2  2020 " D "/a.txt\n", 0, NULL, B("ls"), "-lt", D "/a.txt", D "/b.txt");
    s = OUTOF(B("ls"), "-l", D "/exe");
    /* Recent file: "Mon dd HH:MM" */
    CHECK(strncmp(s, "-rwxr-xr-x 1 root root 10 ", 26) == 0 && strlen(s) == 26 + 13 + strlen(D "/exe") + 1 &&
          s[26 + 9] == ':', "ls -l recent: [%s]", s);
    free(s);
    s = OUTOF(B("ls"), "-ld", D "/sub");
    CHECK(strncmp(s, "drwxr-xr-x ", 11) == 0 && strstr(s, " " D "/sub\n"), "ls -ld dir: [%s]", s);
    free(s);
    s = OUTOF(B("ls"), "-l", D);
    CHECK(strncmp(s, "total ", 6) == 0 && strstr(s, " a.txt\n") && strstr(s, " sub\n") && !strstr(s, ".hidden"),
          "ls -l dir: [%s]", s);
    free(s);
    s = OUTOF(B("ls"), "-l", "/dev/null");
    CHECK(s[0] == 'c' && strstr(s, ", ") && strstr(s, " /dev/null\n"), "ls -l device: [%s]", s);
    free(s);

    /* Human sizes, inodes, blocks */
    {
        char buf[1536];
        memset(buf, 'z', sizeof buf);
        write_bytes(D "/h1", buf, sizeof buf);
        write_bytes(D "/h2", buf, 1000);
    }
    s = OUTOF(B("ls"), "-lh", D "/h1");
    CHECK(strstr(s, " 1.5K ") != NULL, "ls -lh 1536: [%s]", s);
    free(s);
    s = OUTOF(B("ls"), "-lh", D "/h2");
    CHECK(strstr(s, " 1000 ") != NULL, "ls -lh 1000: [%s]", s);
    free(s);
    s = OUTOF(B("ls"), "-i", D "/a.txt");
    {
        struct stat st;
        char want[128];
        stat(D "/a.txt", &st);
        snprintf(want, sizeof want, "%lu " D "/a.txt\n", (unsigned long) st.st_ino);
        CHECK(strcmp(s, want) == 0, "ls -i: [%s] want [%s]", s, want);
    }
    free(s);
    s = OUTOF(B("ls"), "-s", D "/a.txt");
    CHECK(s[0] >= '0' && s[0] <= '9' && strstr(s, " " D "/a.txt\n"), "ls -s: [%s]", s);
    free(s);
    unlink(D "/h1");
    unlink(D "/h2");

    /* Columns (stdout is a pipe: -C forces them, COLUMNS gives the width) */
    setenv("COLUMNS", "20", 1);
    OUT("a.txt  exe\nb.txt  sub\n", 0, NULL, B("ls"), "-C", D);
    setenv("COLUMNS", "80", 1);
    OUT("a.txt  b.txt  exe  sub\n", 0, NULL, B("ls"), "-C", D);
    unsetenv("COLUMNS");

    /* Symbolic links (tmpfs) */
    if (symlink("a.txt", D "/lnk") == 0) {
        s = OUTOF(B("ls"), "-l", D "/lnk");
        CHECK(s[0] == 'l' && strstr(s, " " D "/lnk -> a.txt\n"), "ls -l link: [%s]", s);
        free(s);
        OUT(D "/lnk@\n", 0, NULL, B("ls"), "-F", D "/lnk");
        OUT(D "/lnk\n", 0, NULL, B("ls"), D "/lnk");
        s = OUTOF(B("ls"), "-lL", D "/lnk");
        CHECK(s[0] == '-' && strstr(s, " 100 "), "ls -lL link: [%s]", s);
        free(s);
    } else {
        printf("note: symlink on /tmp failed (%s), link checks skipped\n", strerror(errno));
    }

    /* Errors */
    ERR("ls: " D "/nope: No such file or directory", 2, NULL, B("ls"), D "/nope");
    OUT(D "/a.txt\n", 2, NULL, B("ls"), D "/nope", D "/a.txt");
    ERR("usage", 2, NULL, B("ls"), "-Z");

    /* Empty directory and FAT directories */
    mkdir(D "/empty", 0755);
    OUT("", 0, NULL, B("ls"), D "/empty");
    s = OUTOF(B("ls"), "/bin");
    CHECK(strstr(s, "\nls\n") && strstr(s, "\ncat\n"), "ls /bin: [%.60s...]", s);
    free(s);

    remove_tree(D);
    return prog_done("ls");
}
