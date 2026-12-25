/* Identity, sessions, uname, umask, devices, /proc, console ioctls, fcntl flags */
#include "rt.h"

static int new_session(void *arg)
{
    long sid;

    (void) arg;
    sid = sc0(setsid);
    if (sid != sc0(getpid) || sc1(getsid, 0) != sid || sc1(getpgid, 0) != sid)
        return 1;
    /* A session leader can't create another one */
    if (sc0(setsid) != -EPERM)
        return 2;
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    static char buf[4096];
    struct utsname u;
    struct stat st;
    long fd, n;

    (void) argc;
    (void) argv;
    (void) envp;

    CHECK(sc0(getpid) > 1);
    CHECK(sc0(getppid) >= 1);
    CHECK_EQ(sc0(getuid), 0);
    CHECK_EQ(sc0(geteuid), 0);
    CHECK_EQ(sc0(getgid), 0);
    CHECK_EQ(sc0(getegid), 0);
    CHECK_EQ(sc1(setuid, 0), 0);
    CHECK_EQ(sc1(setuid, 5), -EPERM);
    CHECK_EQ(wait_for(spawn(new_session, NULL)), 0);
    /* init (pid 1) can't be killed or stopped from user space */
    CHECK_EQ(sc2(kill, 1, SIGKILL), 0);
    CHECK_EQ(sc2(kill, 1, SIGSTOP), 0);
    CHECK_EQ(sc2(kill, 1, 0), 0);

    CHECK_EQ(sc1(uname, &u), 0);
    CHECK(!strcmp(u.sysname, "butos"));
    CHECK(!strcmp(u.machine, "i686"));
    CHECK_EQ(sc2(sethostname, "testhost", 8), 0);
    CHECK_EQ(sc1(uname, &u), 0);
    CHECK(!strcmp(u.nodename, "testhost"));
    CHECK_EQ(sc2(sethostname, "butos", 5), 0);

    CHECK_EQ(sc1(umask, 077), 022);
    CHECK_EQ(sc1(umask, 022), 077);

    /* /dev */
    fd = sc3(open, "/dev/null", O_RDWR, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(write, fd, "abc", 3), 3);
    CHECK_EQ(sc3(read, fd, buf, 10), 0);
    sc1(close, fd);
    fd = sc3(open, "/dev/zero", O_RDONLY, 0);
    memset(buf, 1, 100);
    CHECK_EQ(sc3(read, fd, buf, 100), 100);
    CHECK(buf[0] == 0 && buf[99] == 0);
    sc1(close, fd);
    CHECK_EQ(sc2(stat, "/dev/console", &st), 0);
    CHECK(S_ISCHR(st.st_mode));
    CHECK_EQ(sc2(stat, "/dev", &st), 0);
    CHECK(S_ISDIR(st.st_mode));

    /* Console ioctls (fd 1 is the console under the runner) */
    fd = sc3(open, "/dev/console", O_RDWR, 0);
    CHECK(fd >= 0);
    {
        struct winsize ws;
        struct termios tio;

        CHECK_EQ(sc3(ioctl, fd, TIOCGWINSZ, &ws), 0);
        CHECK_EQ(ws.ws_row, 25);
        CHECK_EQ(ws.ws_col, 80);
        CHECK_EQ(sc3(ioctl, fd, TCGETS, &tio), 0);
        CHECK(tio.c_lflag & ICANON);
        CHECK_EQ(sc3(ioctl, fd, 0x7fff, 0), -ENOTTY);
    }
    sc1(close, fd);
    fd = sc3(open, "/dev/null", O_RDONLY, 0);
    CHECK_EQ(sc3(ioctl, fd, TCGETS, buf), -ENOTTY);
    sc1(close, fd);

    /* /proc */
    n = read_file("/proc/self/status", buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(strstr(buf, "misc") != NULL);
    CHECK(strstr(buf, "SigCgt:\t") != NULL);
    n = read_file("/proc/self/cmdline", buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(!strcmp(buf, "misc"));
    n = read_file("/proc/meminfo", buf, sizeof(buf));
    CHECK(n > 0);
    n = read_file("/proc/uptime", buf, sizeof(buf));
    CHECK(n > 0);
    CHECK_EQ(sc2(stat, "/proc/1", &st), 0);
    CHECK(S_ISDIR(st.st_mode));
    CHECK_EQ(sc2(stat, "/proc/30000", &st), -ENOENT);

    /* fcntl descriptor flags */
    fd = sc3(open, "/dev/null", O_RDONLY | O_CLOEXEC, 0);
    CHECK_EQ(sc3(fcntl, fd, F_GETFD, 0), FD_CLOEXEC);
    CHECK_EQ(sc3(fcntl, fd, F_SETFD, 0), 0);
    CHECK_EQ(sc3(fcntl, fd, F_GETFD, 0), 0);
    CHECK_EQ(sc3(fcntl, fd, F_GETFL, 0) & O_ACCMODE, O_RDONLY);
    CHECK_EQ(sc3(fcntl, fd, 999, 0), -EINVAL);
    sc1(close, fd);
    CHECK_EQ(sc3(fcntl, 50, F_GETFD, 0), -EBADF);

    /* Descriptor table limit */
    {
        long last = 0, count = 0;

        while ((fd = sc3(open, "/dev/null", O_RDONLY, 0)) >= 0) {
            last = fd;
            count++;
        }
        CHECK_EQ(fd, -EMFILE);
        CHECK_EQ(last, 63);
        for (long i = last - count + 1; i <= last; i++)
            sc1(close, i);
    }

    {
        struct butos_meminfo mi;

        CHECK_EQ(sc1(meminfo, &mi), 0);
        CHECK(mi.total_kb > 0 && mi.free_kb > 0 && mi.free_kb <= mi.total_kb);
    }
    n = sc3(klog, buf, sizeof(buf), 0);
    CHECK(n > 0);
    return 0;
}
