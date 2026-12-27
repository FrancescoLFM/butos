/* /proc: self, per-process files and links, global files */
#include "fsutil.h"

static char buf[8192], expect[64], path[128];

static int child_sleeps(void *arg)
{
    (void) arg;
    sleep_ms(5000);
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    long pid = sc0(getpid), n, fd, fd2;
    struct stat st;
    pid_t child;

    (void) argc;
    (void) envp;

    /* self */
    n = sc3(readlink, "/proc/self", buf, sizeof(buf));
    rt_snprintf(expect, sizeof(expect), "%ld", pid);
    CHECK_EQ(n, strlen(expect));
    CHECK(!memcmp(buf, expect, (size_t) n));
    CHECK_EQ(sc2(lstat, "/proc/self", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFLNK);
    CHECK_EQ(sc2(stat, "/proc/self", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFDIR);

    /* status, stat, cmdline */
    CHECK(read_file("/proc/self/status", buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "Name:\tprocfs") != NULL);
    rt_snprintf(expect, sizeof(expect), "\nPid:\t%ld\n", pid);
    CHECK(strstr(buf, expect) != NULL);
    CHECK(strstr(buf, "State:\tR (running)") != NULL);
    CHECK(read_file("/proc/self/stat", buf, sizeof(buf)) > 0);
    rt_snprintf(expect, sizeof(expect), "%ld (procfs) R ", pid);
    CHECK(!strncmp(buf, expect, strlen(expect)));
    n = read_file("/proc/self/cmdline", buf, sizeof(buf));
    CHECK_EQ(n, strlen(argv[0]) + 1);
    CHECK(!strcmp(buf, argv[0]));
    CHECK_EQ(sc3(open, "/proc/self/status", O_WRONLY, 0), -EACCES);

    /* cwd link */
    CHECK_EQ(sc1(chdir, "/test"), 0);
    n = sc3(readlink, "/proc/self/cwd", buf, sizeof(buf));
    CHECK_EQ(n, 5);
    CHECK(!memcmp(buf, "/test", 5));
    CHECK_EQ(sc2(stat, "/proc/self/cwd/fs", &st), 0);
    CHECK_EQ(st.st_mode & S_IFMT, S_IFDIR);

    /* fd links: a file, a directory, a pipe */
    CHECK(write_file("/tmp/procfs.txt", "via fd link", 11) == 11);
    fd = sc3(open, "/tmp/procfs.txt", O_RDONLY, 0);
    CHECK(fd >= 0);
    rt_snprintf(path, sizeof(path), "/proc/self/fd/%ld", fd);
    n = sc3(readlink, path, buf, sizeof(buf));
    CHECK_EQ(n, 15);
    CHECK(!memcmp(buf, "/tmp/procfs.txt", 15));
    /* Opening the link reopens the file, even after unlink */
    CHECK_EQ(sc1(unlink, "/tmp/procfs.txt"), 0);
    fd2 = sc3(open, path, O_RDONLY, 0);
    CHECK(fd2 >= 0);
    CHECK_EQ(sc3(read, fd2, buf, sizeof(buf)), 11);
    CHECK(!memcmp(buf, "via fd link", 11));
    sc1(close, fd2);
    sc1(close, fd);
    CHECK(dir_has("/proc/self/fd", "0"));
    CHECK(dir_has("/proc/self/fd", "1"));
    {
        int p[2];

        CHECK_EQ(sc1(pipe, p), 0);
        rt_snprintf(path, sizeof(path), "/proc/self/fd/%d", p[1]);
        n = sc3(readlink, path, buf, sizeof(buf));
        CHECK(n > 5 && !memcmp(buf, "pipe:", 5));
        /* Opening it shares the pipe */
        fd = sc3(open, path, O_WRONLY, 0);
        CHECK(fd >= 0);
        CHECK_EQ(sc3(write, fd, "pp", 2), 2);
        CHECK_EQ(sc3(read, p[0], buf, 2), 2);
        CHECK(!memcmp(buf, "pp", 2));
        sc1(close, fd);
        sc1(close, p[0]);
        sc1(close, p[1]);
    }

    /* Another process: listed in /proc while alive */
    child = spawn(child_sleeps, NULL);
    rt_snprintf(expect, sizeof(expect), "%d", child);
    CHECK(dir_has("/proc", expect));
    rt_snprintf(path, sizeof(path), "/proc/%d/status", child);
    /* It may not have reached its sleep yet */
    for (int tries = 0; tries < 100; tries++) {
        CHECK(read_file(path, buf, sizeof(buf)) > 0);
        if (strstr(buf, "State:\tS (sleeping)") != NULL)
            break;
        sleep_ms(10);
    }
    CHECK(strstr(buf, "State:\tS (sleeping)") != NULL);
    rt_snprintf(expect, sizeof(expect), "PPid:\t%ld\n", pid);
    CHECK(strstr(buf, expect) != NULL);
    sc2(kill, child, SIGKILL);
    wait_for(child);
    CHECK_EQ(file_size(path), -ENOENT);
    CHECK_EQ(file_size("/proc/99999/status"), -ENOENT);
    CHECK(dir_has("/proc", "self"));

    /* Global files */
    CHECK(read_file("/proc/meminfo", buf, sizeof(buf)) > 0);
    CHECK(!strncmp(buf, "MemTotal:", 9));
    CHECK(strstr(buf, "MemFree:") != NULL);
    CHECK(read_file("/proc/uptime", buf, sizeof(buf)) > 0);
    CHECK(buf[0] >= '0' && buf[0] <= '9' && strstr(buf, ".") != NULL);
    CHECK(read_file("/proc/stat", buf, sizeof(buf)) > 0);
    CHECK(!strncmp(buf, "cpu  ", 5));
    CHECK(strstr(buf, "\ncpu0 ") != NULL && strstr(buf, "\nbtime ") != NULL);
    CHECK(read_file("/proc/loadavg", buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "/") != NULL);
    CHECK(read_file("/proc/mounts", buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, " / ext2 rw") != NULL);
    CHECK(read_file("/proc/partitions", buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, " hda\n") != NULL);
    CHECK(strstr(buf, " hda1\n") != NULL);
    CHECK(read_file("/proc/cpuinfo", buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "vendor_id") != NULL);
    CHECK(strstr(buf, "flags") != NULL);
    CHECK(read_file("/proc/version", buf, sizeof(buf)) > 0);
    CHECK(!strncmp(buf, "butos version ", 14));
    CHECK(dir_has("/proc", "meminfo"));
    CHECK(dir_has("/proc", "cpuinfo"));
    CHECK_EQ(sc3(open, "/proc/newfile", O_CREAT | O_WRONLY, 0644) < 0, 1);

    rt_printf("procfs: ok\n");
    return 0;
}
