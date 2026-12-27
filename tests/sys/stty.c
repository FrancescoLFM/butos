/* stty on /dev/console: -a, -g round trip, flags, size */
#include "systest.h"
#include <termios.h>
#include <sys/ioctl.h>

int main(void)
{
    struct termios t;
    int fd = open("/dev/console", O_RDWR), st;
    char *out, *saved, size[32], rows_cols[48];
    struct winsize ws;

    if (fd < 0 || tcgetattr(fd, &t) < 0) {
        printf("SKIP: no terminal on /dev/console\n");
        return prog_done("stty");
    }
    /* It depends on the video mode */
    CHECK(ioctl(fd, TIOCGWINSZ, &ws) == 0, "TIOCGWINSZ");
    snprintf(size, sizeof(size), "%d %d\n", ws.ws_row, ws.ws_col);
    snprintf(rows_cols, sizeof(rows_cols), "rows %d; columns %d;", ws.ws_row, ws.ws_col);
    out = RUN(&st, "/bin/stty", "-F", "/dev/console", "-a");
    CHECK(st == 0 && strncmp(out, "speed ", 6) == 0 && strstr(out, "icanon") != NULL &&
          strstr(out, "intr = ^C;") != NULL && strstr(out, rows_cols) != NULL,
          "stty -a: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/stty", "-F", "/dev/console");
    CHECK(st == 0 && strncmp(out, "speed ", 6) == 0, "stty: [%s]", out);
    free(out);
    EXPECT_OUT(size, 0, NULL, "/bin/stty", "-F", "/dev/console", "size");

    saved = RUN(&st, "/bin/stty", "-F", "/dev/console", "-g");
    CHECK(st == 0 && strchr(saved, ':') != NULL, "stty -g: [%s]", saved);
    saved[strcspn(saved, "\n")] = '\0';

    EXPECT_OUT("", 0, NULL, "/bin/stty", "-F", "/dev/console", "-echo", "-icanon", "min", "3", "intr", "^X");
    tcgetattr(fd, &t);
    CHECK(!(t.c_lflag & ECHO) && !(t.c_lflag & ICANON) && t.c_cc[VMIN] == 3 && t.c_cc[VINTR] == 24,
          "flags not applied: lflag %o min %d intr %d", t.c_lflag, t.c_cc[VMIN], t.c_cc[VINTR]);
    EXPECT_OUT("", 0, NULL, "/bin/stty", "-F", "/dev/console", "raw");
    tcgetattr(fd, &t);
    CHECK(!(t.c_lflag & ISIG) && !(t.c_oflag & OPOST) && !(t.c_iflag & ICRNL), "raw: %o %o %o",
          t.c_iflag, t.c_oflag, t.c_lflag);
    EXPECT_OUT("", 0, NULL, "/bin/stty", "-F", "/dev/console", "sane");
    tcgetattr(fd, &t);
    CHECK((t.c_lflag & (ECHO | ICANON | ISIG)) == (ECHO | ICANON | ISIG) && t.c_cc[VINTR] == 3 &&
          (t.c_oflag & OPOST), "sane: lflag %o", t.c_lflag);
    EXPECT_OUT("", 0, NULL, "/bin/stty", "-F", "/dev/console", saved);
    out = RUN(&st, "/bin/stty", "-F", "/dev/console", "-g");
    out[strcspn(out, "\n")] = '\0';
    CHECK(strcmp(out, saved) == 0, "restore: [%s] != [%s]", out, saved);
    free(out);
    free(saved);
    EXPECT_OUT("", 1, NULL, "/bin/stty", "-F", "/dev/console", "bogus");
    /* stdin is a pipe: not a terminal */
    EXPECT_OUT("", 1, NULL, "/bin/stty");
    close(fd);
    return prog_done("stty");
}
