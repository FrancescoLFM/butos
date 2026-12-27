/* Terminals: termios round trips, VMIN/VTIME timeouts, window size, job control ioctls */
#include "fsutil.h"

int main(int argc, char **argv, char **envp)
{
    struct termios t, saved, back;
    struct winsize ws;
    long fd, start, elapsed, n;
    int avail;
    pid_t pgrp, sid;
    char c;

    (void) argc;
    (void) argv;
    (void) envp;

    /* The console: cooked mode by default */
    CHECK_EQ(sc3(ioctl, 0, TCGETS, &t), 0);
    CHECK(t.c_lflag & ICANON);
    CHECK(t.c_lflag & ISIG);
    CHECK(t.c_oflag & OPOST);
    CHECK_EQ(t.c_cc[VINTR], 3);
    CHECK_EQ(sc3(ioctl, 0, TIOCGWINSZ, &ws), 0);
    /* The VGA text screen, or more on a frame buffer */
    CHECK(ws.ws_row >= 25);
    CHECK(ws.ws_col >= 80);

    /* The runner made this process group the foreground one of its terminal */
    CHECK_EQ(sc3(ioctl, 0, TIOCGPGRP, &pgrp), 0);
    CHECK_EQ(pgrp, sc1(getpgid, 0));
    CHECK_EQ(sc3(ioctl, 0, TIOCGSID, &sid), 0);
    CHECK_EQ(sid, sc1(getsid, 0));
    fd = sc3(open, "/dev/tty", O_RDWR, 0);
    CHECK(fd >= 0);
    sc1(close, fd);

    /* ttyS0 */
    fd = sc3(open, "/dev/ttyS0", O_RDWR | O_NOCTTY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(ioctl, fd, TCGETS, &saved), 0);
    t = saved;
    t.c_lflag &= ~(ICANON | ECHO | ISIG);
    t.c_iflag &= ~ICRNL;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 3;
    CHECK_EQ(sc3(ioctl, fd, TCSETS, &t), 0);
    CHECK_EQ(sc3(ioctl, fd, TCGETS, &back), 0);
    CHECK(!memcmp(&t, &back, sizeof(t)));

    /* VMIN = 0, VTIME = 3: read returns 0 after about 300 ms without input */
    start = now_ms();
    n = sc3(read, fd, &c, 1);
    elapsed = now_ms() - start;
    CHECK_EQ(n, 0);
    CHECK(elapsed >= 250 && elapsed < 2000);

    /* VMIN = 0, VTIME = 0: polling read */
    t.c_cc[VTIME] = 0;
    CHECK_EQ(sc3(ioctl, fd, TCSETSF, &t), 0);
    start = now_ms();
    CHECK_EQ(sc3(read, fd, &c, 1), 0);
    CHECK(now_ms() - start < 200);
    CHECK_EQ(sc3(ioctl, fd, FIONREAD, &avail), 0);
    CHECK_EQ(avail, 0);
    CHECK_EQ(sc3(ioctl, fd, TCFLSH, TCIOFLUSH), 0);
    CHECK_EQ(sc3(ioctl, fd, TCFLSH, 77), -EINVAL);

    /* O_NONBLOCK through FIONBIO */
    {
        int on = 1;

        t.c_cc[VMIN] = 1;
        CHECK_EQ(sc3(ioctl, fd, TCSETSW, &t), 0);
        CHECK_EQ(sc3(ioctl, fd, FIONBIO, &on), 0);
        CHECK_EQ(sc3(read, fd, &c, 1), -EAGAIN);
        on = 0;
        CHECK_EQ(sc3(ioctl, fd, FIONBIO, &on), 0);
    }

    /* Output goes out as written (OPOST cleared: no CR added) */
    t.c_oflag &= ~OPOST;
    CHECK_EQ(sc3(ioctl, fd, TCSETS, &t), 0);
    CHECK_EQ(sc3(write, fd, "ttyS0 raw\r\n", 11), 11);

    /* Window size round trip */
    ws.ws_row = 40;
    ws.ws_col = 100;
    ws.ws_xpixel = ws.ws_ypixel = 0;
    CHECK_EQ(sc3(ioctl, fd, TIOCSWINSZ, &ws), 0);
    memset(&ws, 0, sizeof(ws));
    CHECK_EQ(sc3(ioctl, fd, TIOCGWINSZ, &ws), 0);
    CHECK_EQ(ws.ws_row, 40);
    CHECK_EQ(ws.ws_col, 100);

    /* Not our controlling terminal */
    CHECK_EQ(sc3(ioctl, fd, TIOCGPGRP, &pgrp), -ENOTTY);
    CHECK_EQ(sc3(ioctl, fd, 0x12345, 0), -ENOTTY);

    CHECK_EQ(sc3(ioctl, fd, TCSETS, &saved), 0);
    sc1(close, fd);

    /* Non-terminals */
    fd = sc3(open, "/dev/null", O_RDWR, 0);
    CHECK_EQ(sc3(ioctl, fd, TCGETS, &t), -ENOTTY);
    sc1(close, fd);

    rt_printf("tty: ok\n");
    return 0;
}
