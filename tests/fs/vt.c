/* Terminal emulator: cursor movement checked through cursor position reports (CSI 6n) */
#include "fsutil.h"

static struct termios saved;

static void out(const char *s)
{
    CHECK_EQ(sc3(write, 1, s, strlen(s)), strlen(s));
}

/* Asks the terminal where the cursor is (1-based) */
static void where(int *row, int *col)
{
    char buf[32];
    long n = 0, r;

    out("\033[6n");
    while (n < (long) sizeof(buf) - 1) {
        r = sc3(read, 0, buf + n, 1);
        CHECK(r == 1);
        if (buf[n++] == 'R')
            break;
    }
    buf[n] = '\0';
    CHECK(buf[0] == '\033' && buf[1] == '[');
    *row = *col = 0;
    {
        const char *p = buf + 2;

        while (*p >= '0' && *p <= '9')
            *row = *row * 10 + (*p++ - '0');
        CHECK(*p++ == ';');
        while (*p >= '0' && *p <= '9')
            *col = *col * 10 + (*p++ - '0');
        CHECK(*p == 'R');
    }
}

static void at(int row, int col)
{
    int r, c;

    where(&r, &c);
    if (r != row || c != col) {
        sc3(ioctl, 0, TCSETS, &saved);
        fail("cursor at %d;%d, expected %d;%d", r, c, row, col);
    }
}

int main(int argc, char **argv, char **envp)
{
    struct termios t;
    struct winsize ws;
    int rows, cols;
    char s[32];

    (void) argc;
    (void) argv;
    (void) envp;

    CHECK_EQ(sc3(ioctl, 0, TCGETS, &saved), 0);
    t = saved;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 20;
    CHECK_EQ(sc3(ioctl, 0, TCSETSF, &t), 0);
    /* 80x25 on the VGA text screen, more on a frame buffer */
    CHECK_EQ(sc3(ioctl, 0, TIOCGWINSZ, &ws), 0);
    rows = ws.ws_row;
    cols = ws.ws_col;
    CHECK(rows >= 25 && cols >= 80);

    out("\033[2J\033[H");
    at(1, 1);
    out("\033[5;10H");
    at(5, 10);
    out("\033[2A");
    at(3, 10);
    out("\033[3B\033[4C");
    at(6, 14);
    out("\033[20D");
    at(6, 1);
    out("\033[12G");
    at(6, 12);
    out("\033[9d");
    at(9, 12);
    out("\033[2E");
    at(11, 1);
    out("\033[F");
    at(10, 1);
    out("\033[7;3f");
    at(7, 3);
    /* Movement stops at the edges */
    out("\033[99A\033[99D");
    at(1, 1);
    out("\033[999B\033[999C");
    at(rows, cols);
    /* Text, tabs, backspace, carriage return */
    out("\033[3;1Habc");
    at(3, 4);
    out("\t");
    at(3, 9);
    out("\b\b");
    at(3, 7);
    out("\r");
    at(3, 1);
    /* Save and restore, both forms */
    out("\033[8;8H\0337\033[1;1H\0338");
    at(8, 8);
    out("\033[s\033[20;20H\033[u");
    at(8, 8);
    /* Autowrap: the cursor waits on the last column, the next character wraps */
    rt_snprintf(s, sizeof(s), "\033[4;%dHxy", cols - 1);
    out(s);
    at(4, cols);
    out("z");
    at(5, 2);
    /* Insert/delete, erase, colors and the cursor show/hide don't move the cursor */
    out("\033[10;5H\033[3@\033[2P\033[K\033[1K\033[2K\033[J\033[1;31;44mred\033[0m\033[?25l\033[?25h");
    at(10, 8);
    /* Line feed at the bottom scrolls, the cursor stays on the last row */
    rt_snprintf(s, sizeof(s), "\033[%d;1H\n", rows);
    out(s);
    at(rows, 1);
    out("\033[L\033[M");
    at(rows, 1);
    /* Unknown sequences are ignored */
    out("\033[123;456z\033(B\033[?1049h\033[?1049l");
    at(rows, 1);
    /* UTF-8: one cell per character (è, box drawing, a glyph CP437 lacks), C1 controls
     * take none; a malformed sequence is one '?' and the byte that broke it still counts */
    out("\033[12;1H\303\250\342\224\200\342\202\254");
    at(12, 4);
    out("\302\205");
    at(12, 4);
    out("\303x\200\377");
    at(12, 8);
    out("\342\224\033[5G");
    at(12, 5);

    out("\033[2J\033[H");
    CHECK_EQ(sc3(ioctl, 0, TCSETSF, &saved), 0);
    rt_printf("vt: ok\n");
    return 0;
}
