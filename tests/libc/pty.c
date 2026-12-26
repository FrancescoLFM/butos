/* Pseudo terminals: both ends, job control, hangup, full buffers */

#include "../net/net.h"
#include <dirent.h>
#include <pty.h>
#include <termios.h>
#include <sys/stat.h>

#define BULK    300000

static char buf[8192];

/* Reads from fd until text shows up; what follows it is for the next call */
static void expect(int fd, const char *text)
{
    static char in[8192];
    size_t n = strlen(in);
    char *p;

    while ((p = strstr(in, text)) == NULL) {
        ssize_t r;

        if (!(poll1(fd, POLLIN, 5000) & POLLIN) || n + 1 == sizeof(in)) {
            fprintf(stderr, "waiting for '%s', got '%s'\n", text, in);
            exit(1);
        }
        r = read(fd, in + n, sizeof(in) - 1 - n);
        CHECK(r > 0);
        n += (size_t) r;
        in[n] = '\0';
    }
    p += strlen(text);
    memmove(in, p, strlen(p) + 1);
}

static void say(int fd, const char *text)
{
    write_all(fd, text, strlen(text));
}

static void raw(int fd)
{
    struct termios t;

    CHECK_EQ(tcgetattr(fd, &t), 0);
    cfmakeraw(&t);
    CHECK_EQ(tcsetattr(fd, TCSANOW, &t), 0);
}

static int listed(const char *name)
{
    DIR *d = opendir("/dev/pts");
    struct dirent *de;
    int found = 0;

    CHECK(d != NULL);
    while ((de = readdir(d)) != NULL)
        found |= strcmp(de->d_name, name) == 0;
    closedir(d);
    return found;
}

static void test_names(void)
{
    struct stat st;
    char name[32];
    int m, s, m2;

    m = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(m >= 0);
    CHECK(isatty(m));
    CHECK_EQ(grantpt(m), 0);
    CHECK(ptsname(m) != NULL);
    strcpy(name, ptsname(m));
    CHECK(strncmp(name, "/dev/pts/", 9) == 0);
    CHECK_ERR(open(name, O_RDWR | O_NOCTTY), EIO);      /* still locked */
    CHECK_EQ(unlockpt(m), 0);
    s = open(name, O_RDWR | O_NOCTTY);
    CHECK(s >= 0);
    CHECK(isatty(s));
    CHECK(ttyname(s) != NULL);
    CHECK_EQ(strcmp(ttyname(s), name), 0);
    CHECK(listed(name + 9));
    CHECK_EQ(stat(name, &st), 0);
    CHECK(S_ISCHR(st.st_mode));
    CHECK_EQ(stat("/dev/pts/../pts/.", &st), 0);
    CHECK(S_ISDIR(st.st_mode));
    CHECK_ERR(open("/dev/pts/63", O_RDWR), ENOENT);
    CHECK_ERR(open("/dev/pts/00", O_RDWR), ENOENT);

    /* A second one, at the same time */
    m2 = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(m2 >= 0);
    CHECK(strcmp(ptsname(m2), name) != 0);
    close(m2);

    /* The name goes away with the master, the number can't be used until the slave is closed */
    close(m);
    CHECK(!listed(name + 9));
    CHECK_ERR(open(name, O_RDWR), ENOENT);
    m = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(strcmp(ptsname(m), name) != 0);
    CHECK_EQ(read(s, buf, 1), 0);
    CHECK_ERR(write(s, "x", 1), EIO);
    CHECK_ERR(ioctl(s, TIOCGWINSZ, buf), EIO);
    CHECK(poll1(s, POLLIN, 0) & POLLHUP);
    close(s);
    close(m);
    CHECK_ERR(grantpt(0), EINVAL);
    CHECK_ERR(grantpt(77), EBADF);
}

static void test_data(void)
{
    struct winsize ws = { 30, 100, 0, 0 }, back;
    char name[32];
    int m, s, n;

    CHECK_EQ(openpty(&m, &s, name, NULL, &ws), 0);
    CHECK_EQ(ioctl(m, TIOCGWINSZ, &back), 0);
    CHECK_EQ(back.ws_row, 30);
    CHECK_EQ(back.ws_col, 100);
    CHECK_EQ(poll1(m, POLLIN | POLLOUT, 0), POLLOUT);
    CHECK_EQ(poll1(s, POLLIN | POLLOUT, 0), POLLOUT);

    /* Cooked: echo, editing, output with carriage returns */
    say(m, "hellp\177o\r");
    CHECK_EQ(read(s, buf, sizeof(buf)), 6);
    CHECK_EQ(memcmp(buf, "hello\n", 6), 0);
    CHECK_EQ(ioctl(m, FIONREAD, &n), 0);
    CHECK_EQ(n, 11);
    CHECK_EQ(read(m, buf, sizeof(buf)), 11);
    CHECK_EQ(memcmp(buf, "hellp\b \bo\r\n", 11), 0);
    say(s, "a\nb");
    CHECK_EQ(read(m, buf, sizeof(buf)), 4);
    CHECK_EQ(memcmp(buf, "a\r\nb", 4), 0);
    say(m, "\004");
    CHECK_EQ(read(s, buf, sizeof(buf)), 0);

    /* Raw: as it is */
    raw(s);
    say(m, "\003\r\177");
    CHECK_EQ(read(s, buf, sizeof(buf)), 3);
    CHECK_EQ(memcmp(buf, "\003\r\177", 3), 0);

    /* Neither side takes more than it can hold */
    CHECK_EQ(fcntl(m, F_SETFL, O_NONBLOCK), 0);
    CHECK_EQ(fcntl(s, F_SETFL, O_NONBLOCK), 0);
    memset(buf, 'x', sizeof(buf));
    CHECK_EQ(write(m, buf, sizeof(buf)), 4096);
    CHECK_ERR(write(m, buf, 1), EAGAIN);
    CHECK_EQ(poll1(m, POLLOUT, 0), 0);
    CHECK_EQ(read(s, buf, 100), 100);
    CHECK_EQ(poll1(m, POLLOUT, 0), POLLOUT);
    CHECK_EQ(tcflush(s, TCIFLUSH), 0);
    CHECK_ERR(read(s, buf, 1), EAGAIN);
    while ((n = (int) write(s, buf, sizeof(buf))) > 0)
        ;
    CHECK_EQ(errno, EAGAIN);
    CHECK_EQ(poll1(s, POLLOUT, 0), 0);
    close(s);

    /* What the slave left, then the end; until somebody opens it again */
    for (long total = 0;; total += n) {
        n = (int) read(m, buf, sizeof(buf));
        if (n < 0) {
            CHECK_EQ(errno, EIO);
            CHECK(total > 60000);
            break;
        }
    }
    CHECK_EQ(poll1(m, POLLIN, 0), POLLHUP);
    s = open(name, O_RDWR | O_NOCTTY);
    CHECK(s >= 0);
    CHECK_EQ(poll1(m, POLLIN, 0), 0);
    close(m);
    close(s);
}

static int bulk_echo(void *arg)
{
    int fd = *(int *) arg;

    for (long left = BULK; left > 0;) {
        ssize_t n = read(fd, buf, sizeof(buf));

        CHECK(n > 0);
        write_all(fd, buf, (size_t) n);
        left -= n;
    }
    return 0;
}

static int bulk_type(void *arg)
{
    static unsigned char data[BULK];

    for (int i = 0; i < BULK; i++)
        data[i] = PATTERN(i);
    write_all(*(int *) arg, data, BULK);
    return 0;
}

/* Much more than the buffers hold, there and back with blocking calls */
static void test_bulk(void)
{
    static unsigned char back[BULK];
    pid_t a, b;
    int m, s;

    CHECK_EQ(openpty(&m, &s, NULL, NULL, NULL), 0);
    raw(s);
    a = spawn(bulk_echo, &s);
    b = spawn(bulk_type, &m);
    CHECK_EQ(read_all(m, back, BULK), BULK);
    for (int i = 0; i < BULK; i++)
        CHECK_EQ(back[i], PATTERN(i));
    wait_ok(a);
    wait_ok(b);
    close(m);
    close(s);
}

static void on_winch(int sig)
{
    struct winsize ws;

    (void) sig;
    if (ioctl(0, TIOCGWINSZ, &ws) == 0)
        dprintf(1, "size %dx%d\n", ws.ws_col, ws.ws_row);
}

static void test_shell(void)
{
    struct winsize ws = { 40, 120, 0, 0 };
    pid_t pid, pgrp;
    int m, st;

    /* Signals from the keyboard go to the foreground group, and the session stays */
    pid = forkpty(&m, NULL, NULL, NULL);
    CHECK(pid >= 0);
    if (pid == 0) {
        setenv("PS1", "ready> ", 1);
        execl("/bin/sh", "sh", "-i", (char *) NULL);
        _exit(127);
    }
    expect(m, "ready> ");
    CHECK_EQ(tcgetpgrp(m), pid);
    say(m, "sleep 100; echo status=$?\r");
    expect(m, "$?");
    do {
        usleep(20000);
        CHECK_EQ(ioctl(m, TIOCGPGRP, &pgrp), 0);
    } while (pgrp == pid);
    say(m, "\003");
    expect(m, "status=130");
    expect(m, "ready> ");
    say(m, "tty; sleep 100\r");
    expect(m, "/dev/pts/");
    usleep(100000);
    say(m, "\032");
    expect(m, "ready> ");
    say(m, "jobs; echo si''ze=$(stty size)\r");
    expect(m, "sleep 100");
    expect(m, "size=24 80");
    CHECK_EQ(ioctl(m, TIOCSWINSZ, &ws), 0);
    say(m, "echo si''ze=$(stty size)\r");
    expect(m, "size=40 120");
    say(m, "fg\r");
    expect(m, "sleep 100\r\n");
    usleep(100000);
    say(m, "\003");
    expect(m, "ready> ");
    say(m, "exit 7\r");
    CHECK_EQ(waitpid(pid, &st, 0), pid);
    CHECK(WIFEXITED(st));
    CHECK_EQ(WEXITSTATUS(st), 7);
    close(m);

    /* A new size is a signal; closing the master hangs up */
    pid = forkpty(&m, NULL, NULL, NULL);
    CHECK(pid >= 0);
    if (pid == 0) {
        signal(SIGWINCH, on_winch);
        say(1, "go\n");
        for (;;)
            pause();
    }
    expect(m, "go");
    CHECK_EQ(ioctl(m, TIOCSWINSZ, &ws), 0);
    expect(m, "size 120x40");
    close(m);
    CHECK_EQ(waitpid(pid, &st, 0), pid);
    CHECK(WIFSIGNALED(st));
    CHECK_EQ(WTERMSIG(st), SIGHUP);
}

/* All of them, more than once: nothing is lost */
static void test_many(void)
{
    int m[80], n;

    for (int round = 0; round < 5; round++) {
        for (n = 0; n < 50; n++) {
            m[n] = posix_openpt(O_RDWR | O_NOCTTY);
            CHECK(m[n] >= 0);
        }
        while (n > 0)
            close(m[--n]);
    }
}

int main(void)
{
    test_names();
    test_data();
    test_bulk();
    test_shell();
    test_many();
    return 0;
}
