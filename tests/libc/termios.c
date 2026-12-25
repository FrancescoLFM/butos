/* termios on the console: tcgetattr/tcsetattr round trip, window size */

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "t.h"

int main(void)
{
    struct termios t, t2, orig;
    struct winsize ws;
    int fd = -1;
    static const char *const devs[] = { "/dev/tty", "/dev/console", "/dev/tty0" };
    unsigned i;

    if (isatty(0))
        fd = 0;
    for (i = 0; fd < 0 && i < sizeof devs / sizeof devs[0]; i++)
        fd = open(devs[i], O_RDWR | O_NOCTTY);
    if (fd < 0 || tcgetattr(fd, &orig) != 0) {
        printf("termios: no terminal available, skipped\n");
        return 0;
    }
    CHECK(isatty(fd), "isatty");
    CHECK(orig.c_lflag & ICANON, "canonical mode by default");
    t = orig;
    t.c_lflag &= ~(tcflag_t) (ECHO | ICANON);
    t.c_cc[VMIN] = 1;
    CHECK(tcsetattr(fd, TCSANOW, &t) == 0, "tcsetattr raw");
    CHECK(tcgetattr(fd, &t2) == 0 && !(t2.c_lflag & ICANON) && !(t2.c_lflag & ECHO), "raw mode read back");
    CHECK(tcsetattr(fd, TCSAFLUSH, &orig) == 0, "restore");
    CHECK(tcgetattr(fd, &t2) == 0 && t2.c_lflag == orig.c_lflag, "restored");
    CHECK(cfgetospeed(&orig) == cfgetispeed(&orig), "speeds");
    cfmakeraw(&t);
    CHECK(!(t.c_lflag & (ICANON | ECHO | ISIG)) && (t.c_cflag & CS8) == CS8, "cfmakeraw");
    if (ioctl(fd, TIOCGWINSZ, &ws) == 0)
        CHECK(ws.ws_row > 0 && ws.ws_col > 0, "window size %dx%d", ws.ws_col, ws.ws_row);
    CHECK(ttyname(fd) != NULL, "ttyname");
    CHECK(isatty(-1) == 0 && errno == EBADF, "isatty(-1)");
    return t_done("termios");
}
