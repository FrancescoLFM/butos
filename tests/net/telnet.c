/* telnetd: a session as a telnet client sees it */

#include "tcp.h"
#include <termios.h>

#define PORT    2323

static pid_t server, test_pid;
static char text[70000];
static size_t len;

static void cleanup(void)
{
    if (getpid() == test_pid) {
        if (server > 0)
            kill(server, SIGKILL);
        (void) !system("userdel -r teluser 2>/dev/null");
    }
}

static int dial(void)
{
    struct sockaddr_in a = in(INADDR_LOOPBACK, PORT);

    for (int i = 0; i < 50; i++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);

        CHECK(fd >= 0);
        if (connect(fd, SA(&a), sizeof(a)) == 0)
            return fd;
        close(fd);
        usleep(100000);
    }
    CHECK(!"telnetd started");
    return -1;
}

/* Reads until the n bytes of what show up; they and what was before are taken */
static void expect(int fd, const char *what, size_t n)
{
    for (;;) {
        ssize_t r;
        char *p = memmem(text, len, what, n);

        if (p != NULL) {
            len -= (size_t) (p + n - text);
            memmove(text, p + n, len);
            return;
        }
        if (!(poll1(fd, POLLIN, 5000) & POLLIN) || len == sizeof(text)) {
            fprintf(stderr, "waiting for '%.*s', got '%.*s'\n", (int) n, what, (int) len, text);
            exit(1);
        }
        r = read(fd, text + len, sizeof(text) - len);
        CHECK(r > 0);
        len += (size_t) r;
    }
}

#define EXPECT(fd, s)   expect(fd, s, sizeof(s) - 1)
#define SAY(fd, s)      write_all(fd, s, sizeof(s) - 1)

static void log_in(int fd)
{
    EXPECT(fd, " login: ");
    SAY(fd, "teluser\r");
    EXPECT(fd, "Password: ");
    SAY(fd, "Tel-pw-1\r");
    EXPECT(fd, "$ ");
}

static void test_session(void)
{
    int fd = dial(), n;

    len = 0;
    EXPECT(fd, "\377\373\001\377\373\003\377\375\030\377\375\037\377\375\000");
    /* One byte at a time: commands may be cut anywhere */
    {
        static const char answer[] = "\377\375\001\377\375\003\377\373\000\377\373\030\377\373\037\377\372\037\000\144\000\036\377\360"
                                     "\377\373\042\377\375\005";

        for (size_t i = 0; i < sizeof(answer) - 1; i++) {
            write_all(fd, answer + i, 1);
            usleep(1000);
        }
    }
    EXPECT(fd, "\377\372\030\001\377\360");
    EXPECT(fd, "\377\376\042");         /* doesn't want LINEMODE */
    EXPECT(fd, "\377\374\005");         /* nor has STATUS */
    SAY(fd, "\377\372\030\000XTERM\377\360");
    EXPECT(fd, "(pts/");
    log_in(fd);
    SAY(fd, "echo $TERM $(stty size) $HOME $PWD\r\n");
    EXPECT(fd, "xterm 30 100 /home/teluser /home/teluser\r\n");
    SAY(fd, "\377\372\037\000\120\000\031\377\360stty size\r\000");
    EXPECT(fd, "\r\n25 80\r\n");

    /* Interrupt, by key and by command */
    SAY(fd, "sleep 100; echo =$?\r");
    usleep(300000);
    SAY(fd, "\003");
    EXPECT(fd, "=130");
    SAY(fd, "sleep 100; echo =$?\r");
    usleep(300000);
    SAY(fd, "\377\364");
    EXPECT(fd, "=130");
    SAY(fd, "\377\366");
    EXPECT(fd, "[yes]");

    /* 255 is doubled in both directions, a lone return is followed by a zero */
    SAY(fd, "stty -echo; echo re''ady\r");
    EXPECT(fd, "ready\r\n");
    SAY(fd, "read x; printf '<%s>\\r|' \"$x\"\r");
    usleep(300000);
    SAY(fd, "\377\377\r");
    EXPECT(fd, "<\377\377>\r\000|");

    /* A lot of output, all of it */
    SAY(fd, "i=0; while [ $i -lt 3000 ]; do echo 0123456789012345678901234567890123456789; i=$((i+1)); done; echo the-''end\r");
    n = 0;
    for (;;) {
        char *p;
        ssize_t r;

        while ((p = memmem(text, len, "\r\n", 2)) != NULL) {
            int last = memmem(text, (size_t) (p - text), "the-end", 7) != NULL;

            n += p - text >= 40 && memcmp(p - 40, "0123456789012345678901234567890123456789", 40) == 0;
            len -= (size_t) (p + 2 - text);
            memmove(text, p + 2, len);
            if (last)
                goto done;
        }
        CHECK(poll1(fd, POLLIN, 10000) & POLLIN);
        r = read(fd, text + len, sizeof(text) - len);
        CHECK(r > 0);
        len += (size_t) r;
    }
done:
    CHECK_EQ(n, 3000);

    /* The end of the shell is the end of the connection, also with something left running */
    SAY(fd, "sleep 3 & exit\r");
    while ((n = (int) read(fd, text, sizeof(text))) > 0)
        ;
    CHECK_EQ(n, 0);
    close(fd);
}

/* A client that vanishes: its programs get SIGHUP */
static void test_hangup(void)
{
    int fd = dial(), i;

    len = 0;
    SAY(fd, "\377\374\030");            /* no terminal type */
    log_in(fd);
    SAY(fd, "echo $TERM; trap 'echo hup > /tmp/telnet.hup; exit' HUP; echo se''t\r");
    EXPECT(fd, "vt100\r\n");
    EXPECT(fd, "set\r\n");
    close(fd);
    for (i = 0; i < 50 && access("/tmp/telnet.hup", F_OK) < 0; i++)
        usleep(100000);
    CHECK(i < 50);
    unlink("/tmp/telnet.hup");
}

/* Not a telnet client, and several at once */
static void test_plain(void)
{
    int fd[5];

    for (int i = 0; i < 5; i++)
        fd[i] = dial();
    for (int i = 0; i < 5; i++) {
        len = 0;
        log_in(fd[i]);
        SAY(fd[i], "echo $((6*7))\n");
    }
    for (int i = 0; i < 5; i++) {
        len = 0;
        EXPECT(fd[i], "42\r\n");
        SAY(fd[i], "exit\n");
        while (read(fd[i], text, sizeof(text)) > 0)
            ;
        close(fd[i]);
    }
}

/* Root doesn't get in from the network, not even without a password */
static void test_root(void)
{
    int fd = dial();

    len = 0;
    EXPECT(fd, " login: ");
    SAY(fd, "root\r");
    EXPECT(fd, "Password: ");
    SAY(fd, "\r");
    EXPECT(fd, "Login incorrect");
    close(fd);
    CHECK_EQ(system("grep 'FAILED login of root on pts/' /var/log/auth.log | grep -q 'from 127.0.0.1'"), 0);
}

int main(void)
{
    test_pid = getpid();
    CHECK_EQ(system("userdel -r teluser 2>/dev/null; useradd -m teluser && echo teluser:Tel-pw-1 | chpasswd"), 0);
    atexit(cleanup);
    unlink("/tmp/telnet.hup");
    server = fork();
    CHECK(server >= 0);
    if (server == 0) {
        execlp("telnetd", "telnetd", "-f", "-a", "127.0.0.1", "-p", "2323", (char *) NULL);
        _exit(127);
    }
    test_session();
    test_hangup();
    test_plain();
    test_root();
    return 0;
}
