/* The terminal inside texted: see term.h */
#include <errno.h>
#include <fcntl.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#include "term.h"

#define PARAMS      16
#define DEFAULT     (-1)        /* color */
#define RGB         0x1000000   /* color given as red, green and blue */

enum { BOLD = 1, REVERSE = 2, UNDERLINE = 4 };
enum state { NORMAL, ESCAPE, CSI, CHARSET, SKIP, STRING, STRING_ESCAPE };

struct cell {
    unsigned ch;
    int fg, bg;             /* DEFAULT, one of 256, or RGB */
    int attr;
};

struct cursor {
    int x, y;
    struct cell pen;        /* attributes of what is written */
    int drawing;            /* the letters are line drawing characters */
};

struct term {
    int fd;
    pid_t pid;              /* 0 once it has ended */
    int rows, cols;
    struct cell *cells;
    struct cell *other;     /* the main screen, while the alternate one is shown */
    struct cursor c, saved;
    int top, bottom;        /* scrolling region */
    int wrap;               /* the last column has been written: the next character goes below */
    int hidden, no_wrap, app_keys;
    enum state state;
    int params[PARAMS], nparams;
    char prefix, middle;    /* of a CSI sequence: ? and the like, space and the like */
    unsigned utf;           /* character being received, and its bytes still due */
    int utf_need;
    char reply[32];         /* the last one, for the self-test */
};

static const struct cell blank = { ' ', DEFAULT, DEFAULT, 0 };

/* ------------------------------------------------------------------ screen */

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static struct cell *row_of(const struct term *t, int y)
{
    return t->cells + y * t->cols;
}

/* Erased cells take the background in use */
static void clear(struct term *t, int from, int to)
{
    struct cell c = blank;

    c.bg = t->c.pen.bg;
    for (int i = from; i < to; i++)
        t->cells[i] = c;
}

static void move_to(struct term *t, int x, int y)
{
    t->c.x = clamp(x, 0, t->cols - 1);
    t->c.y = clamp(y, 0, t->rows - 1);
    t->wrap = 0;
}

/* Moves up the rows from top to bottom by n; down if n is negative */
static void scroll_rows(struct term *t, int top, int bottom, int n)
{
    int count = bottom - top + 1, w = t->cols;

    n = clamp(n, -count, count);
    if (n > 0) {
        memmove(row_of(t, top), row_of(t, top + n), (count - n) * w * sizeof(struct cell));
        clear(t, (bottom + 1 - n) * w, (bottom + 1) * w);
    } else if (n < 0) {
        memmove(row_of(t, top - n), row_of(t, top), (count + n) * w * sizeof(struct cell));
        clear(t, top * w, (top - n) * w);
    }
}

static void line_feed(struct term *t)
{
    t->wrap = 0;
    if (t->c.y == t->bottom)
        scroll_rows(t, t->top, t->bottom, 1);
    else if (t->c.y < t->rows - 1)
        t->c.y++;
}

static void reset(struct term *t)
{
    memset(&t->c, 0, sizeof(t->c));
    t->c.pen = blank;
    t->saved = t->c;
    t->top = 0;
    t->bottom = t->rows - 1;
    t->wrap = t->hidden = t->no_wrap = t->app_keys = 0;
    clear(t, 0, t->rows * t->cols);
}

static void put(struct term *t, unsigned ch)
{
    static const char from[] = "jklmnqtuvwxa";
    static const unsigned to[] = { 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x2500, 0x251C, 0x2524, 0x2534, 0x252C,
                                   0x2502, 0x2592 };
    const char *p;
    struct cell *c;

    if (t->c.drawing && ch < 0x80 && (p = strchr(from, (int) ch)) != NULL)
        ch = to[p - from];
    if (t->wrap && !t->no_wrap) {
        t->c.x = 0;
        line_feed(t);
    }
    c = row_of(t, t->c.y) + t->c.x;
    *c = t->c.pen;
    c->ch = ch;
    if (t->c.x == t->cols - 1)
        t->wrap = 1;
    else
        t->c.x++;
}

/* The alternate screen, where full-screen programs leave the main one alone */
static void alternate(struct term *t, int on)
{
    size_t size = t->rows * t->cols * sizeof(struct cell);

    if (on && t->other == NULL) {
        if ((t->other = malloc(size)) == NULL)
            return;
        memcpy(t->other, t->cells, size);
        t->saved = t->c;
        clear(t, 0, t->rows * t->cols);
    } else if (!on && t->other != NULL) {
        memcpy(t->cells, t->other, size);
        free(t->other);
        t->other = NULL;
        t->c = t->saved;
        move_to(t, t->c.x, t->c.y);
    }
}

/* ------------------------------------------------------------------ sequences */

static void reply(struct term *t, const char *s)
{
    snprintf(t->reply, sizeof(t->reply), "%s", s);
    if (t->fd >= 0)
        (void) !write(t->fd, s, strlen(s));
}

/* What follows 38 or 48 from parameter i on. Returns the last one used */
static int color(struct term *t, int i, int *to)
{
    if (i + 2 < t->nparams && t->params[i + 1] == 5) {
        *to = t->params[i + 2] & 255;
        return i + 2;
    }
    if (i + 4 < t->nparams && t->params[i + 1] == 2) {
        *to = RGB | (t->params[i + 2] & 255) << 16 | (t->params[i + 3] & 255) << 8 | (t->params[i + 4] & 255);
        return i + 4;
    }
    return t->nparams;
}

static void attributes(struct term *t)
{
    struct cell *pen = &t->c.pen;

    if (t->nparams == 0)
        t->nparams = 1;
    for (int i = 0; i < t->nparams; i++) {
        int p = t->params[i];

        if (p == 0)
            *pen = blank;
        else if (p == 1)
            pen->attr |= BOLD;
        else if (p == 4)
            pen->attr |= UNDERLINE;
        else if (p == 7)
            pen->attr |= REVERSE;
        else if (p == 22)
            pen->attr &= ~BOLD;
        else if (p == 24)
            pen->attr &= ~UNDERLINE;
        else if (p == 27)
            pen->attr &= ~REVERSE;
        else if (p >= 30 && p <= 37)
            pen->fg = p - 30;
        else if (p == 38)
            i = color(t, i, &pen->fg);
        else if (p == 39)
            pen->fg = DEFAULT;
        else if (p >= 40 && p <= 47)
            pen->bg = p - 40;
        else if (p == 48)
            i = color(t, i, &pen->bg);
        else if (p == 49)
            pen->bg = DEFAULT;
        else if (p >= 90 && p <= 97)
            pen->fg = p - 90 + 8;
        else if (p >= 100 && p <= 107)
            pen->bg = p - 100 + 8;
    }
}

static void private_mode(struct term *t, int on)
{
    for (int i = 0; i < t->nparams; i++) {
        switch (t->params[i]) {
        case 1:
            t->app_keys = on;
            break;
        case 7:
            t->no_wrap = !on;
            break;
        case 25:
            t->hidden = !on;
            break;
        case 47: case 1047: case 1049:
            alternate(t, on);
            break;
        }
    }
}

static void csi(struct term *t, int final)
{
    int n = t->nparams && t->params[0] > 0 ? t->params[0] : 1;
    int mode = t->nparams ? t->params[0] : 0;
    int x = t->c.x, y = t->c.y, at = y * t->cols + x, end = (y + 1) * t->cols;
    int in_region = y >= t->top && y <= t->bottom;
    struct cell *row = row_of(t, y);
    char buf[32];

    if (t->prefix == '?' && !t->middle && (final == 'h' || final == 'l'))
        private_mode(t, final == 'h');
    if (t->prefix || t->middle)
        return;
    switch (final) {
    case 'A':
        move_to(t, x, y >= t->top && y - n < t->top ? t->top : y - n);
        break;
    case 'B': case 'e':
        move_to(t, x, y <= t->bottom && y + n > t->bottom ? t->bottom : y + n);
        break;
    case 'C': case 'a':
        move_to(t, x + n, y);
        break;
    case 'D':
        move_to(t, x - n, y);
        break;
    case 'E':
        move_to(t, 0, y + n);
        break;
    case 'F':
        move_to(t, 0, y - n);
        break;
    case 'G': case '`':
        move_to(t, n - 1, y);
        break;
    case 'H': case 'f':
        move_to(t, t->nparams > 1 && t->params[1] > 0 ? t->params[1] - 1 : 0, n - 1);
        break;
    case 'd':
        move_to(t, x, n - 1);
        break;
    case 'J':
        clear(t, mode ? 0 : at, mode == 1 ? at + 1 : t->rows * t->cols);
        break;
    case 'K':
        clear(t, mode ? y * t->cols : at, mode == 1 ? at + 1 : end);
        break;
    case 'X':
        clear(t, at, at + clamp(n, 1, t->cols - x));
        break;
    case 'L': case 'M':
        if (in_region)
            scroll_rows(t, y, t->bottom, final == 'M' ? n : -clamp(n, 1, t->rows));
        move_to(t, 0, y);
        break;
    case '@':
        n = clamp(n, 1, t->cols - x);
        memmove(row + x + n, row + x, (t->cols - x - n) * sizeof(*row));
        clear(t, at, at + n);
        t->wrap = 0;
        break;
    case 'P':
        n = clamp(n, 1, t->cols - x);
        memmove(row + x, row + x + n, (t->cols - x - n) * sizeof(*row));
        clear(t, end - n, end);
        t->wrap = 0;
        break;
    case 'S':
        scroll_rows(t, t->top, t->bottom, n);
        break;
    case 'T':
        scroll_rows(t, t->top, t->bottom, -clamp(n, 1, t->rows));
        break;
    case 'r':
        t->top = n - 1;
        t->bottom = t->nparams > 1 && t->params[1] > 0 ? t->params[1] - 1 : t->rows - 1;
        if (t->top >= t->bottom || t->bottom >= t->rows) {
            t->top = 0;
            t->bottom = t->rows - 1;
        }
        move_to(t, 0, 0);
        break;
    case 'm':
        attributes(t);
        break;
    case 's':
        t->saved = t->c;
        break;
    case 'u':
        t->c = t->saved;
        move_to(t, t->c.x, t->c.y);
        break;
    case 'n':
        if (mode == 5)
            reply(t, "\033[0n");
        if (mode == 6) {
            snprintf(buf, sizeof(buf), "\033[%d;%dR", y + 1, x + 1);
            reply(t, buf);
        }
        break;
    case 'c':
        reply(t, "\033[?1;2c");
        break;
    }
}

static void escape(struct term *t, int c)
{
    t->state = NORMAL;
    switch (c) {
    case '[':
        t->state = CSI;
        t->nparams = 0;
        t->prefix = t->middle = 0;
        memset(t->params, 0, sizeof(t->params));
        break;
    case ']': case 'P': case '^': case '_':
        t->state = STRING;          /* titles and the like, up to BEL or ESC \ */
        break;
    case '(':
        t->state = CHARSET;
        break;
    case ')': case '*': case '+': case '#': case '%': case ' ':
        t->state = SKIP;
        break;
    case '7':
        t->saved = t->c;
        break;
    case '8':
        t->c = t->saved;
        move_to(t, t->c.x, t->c.y);
        break;
    case 'E':
        t->c.x = 0;
        line_feed(t);
        break;
    case 'D':
        line_feed(t);
        break;
    case 'M':
        t->wrap = 0;
        if (t->c.y == t->top)
            scroll_rows(t, t->top, t->bottom, -1);
        else if (t->c.y > 0)
            t->c.y--;
        break;
    case 'c':
        alternate(t, 0);
        reset(t);
        break;
    }
}

static void control(struct term *t, int c)
{
    switch (c) {
    case '\b':
        move_to(t, t->c.x - 1, t->c.y);
        break;
    case '\t':
        move_to(t, (t->c.x / 8 + 1) * 8, t->c.y);
        break;
    case '\n': case '\v': case '\f':
        line_feed(t);
        break;
    case '\r':
        move_to(t, 0, t->c.y);
        break;
    case 0x18: case 0x1A:
        t->state = NORMAL;
        break;
    case 0x1B:
        t->state = ESCAPE;
        break;
    }
}

static void put_byte(struct term *t, int c)
{
    if (t->state == STRING || t->state == STRING_ESCAPE) {
        if (c == '\a' || (t->state == STRING_ESCAPE && c == '\\'))
            t->state = NORMAL;
        else
            t->state = c == 0x1B ? STRING_ESCAPE : STRING;
        return;
    }
    /* Control characters act inside sequences too */
    if (c < 0x20) {
        t->utf_need = 0;
        control(t, c);
        return;
    }
    switch (t->state) {
    case ESCAPE:
        escape(t, c);
        return;
    case CHARSET:
        t->c.drawing = c == '0';
        t->state = NORMAL;
        return;
    case SKIP:
        t->state = NORMAL;
        return;
    case CSI:
        if (c >= '0' && c <= '9') {
            int *p = &t->params[t->nparams ? t->nparams - 1 : 0];

            if (t->nparams == 0)
                t->nparams = 1;
            if (*p < 10000)
                *p = *p * 10 + c - '0';
        } else if (c == ';' || c == ':') {
            if (t->nparams == 0)
                t->nparams = 1;
            if (t->nparams < PARAMS)
                t->nparams++;
        } else if (c >= '<' && c <= '?') {
            t->prefix = (char) c;
        } else if (c < 0x30) {
            t->middle = (char) c;
        } else {
            t->state = NORMAL;
            if (c <= 0x7E)
                csi(t, c);
        }
        return;
    default:
        break;
    }
    if (c < 0x7F) {
        t->utf_need = 0;
        put(t, (unsigned) c);
    } else if (t->utf_need > 0 && (c & 0xC0) == 0x80) {
        t->utf = t->utf << 6 | (c & 0x3F);
        if (--t->utf_need == 0)
            put(t, t->utf >= 0xA0 && t->utf < 0x110000 && (t->utf & 0xFFFFF800) != 0xD800 ? t->utf : '?');
    } else if (c >= 0xC2 && c <= 0xF4) {
        t->utf_need = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        t->utf = c & (0x3F >> t->utf_need);
    } else if (c != 0x7F) {
        t->utf_need = 0;
        put(t, '?');
    }
}

/* ------------------------------------------------------------------ the shell */

static struct term *term_new(int rows, int cols)
{
    struct term *t = calloc(1, sizeof(*t));

    if (t == NULL)
        return NULL;
    t->fd = -1;
    t->rows = rows > 0 ? rows : 1;
    t->cols = cols > 0 ? cols : 1;
    t->cells = calloc(t->rows * t->cols, sizeof(struct cell));
    if (t->cells == NULL) {
        free(t);
        return NULL;
    }
    reset(t);
    return t;
}

struct term *term_open(int rows, int cols, const char *dir)
{
    struct term *t = term_new(rows, cols);
    struct winsize ws = { 0 };

    if (t == NULL)
        return NULL;
    ws.ws_row = (unsigned short) t->rows;
    ws.ws_col = (unsigned short) t->cols;
    t->pid = forkpty(&t->fd, NULL, NULL, &ws);
    if (t->pid < 0) {
        int e = errno;

        t->fd = -1;
        t->pid = 0;
        term_close(t);
        errno = e;
        return NULL;
    }
    if (t->pid == 0) {
        const char *shell = getenv("SHELL"), *name;

        if (dir != NULL)
            (void) !chdir(dir);
        if (getenv("TERM") == NULL)
            setenv("TERM", "xterm", 1);
        /* Those of the whole screen, if they are there */
        unsetenv("LINES");
        unsetenv("COLUMNS");
        if (shell == NULL || access(shell, X_OK) < 0)
            shell = "/bin/sh";
        name = strrchr(shell, '/');
        execl(shell, name ? name + 1 : shell, (char *) NULL);
        dprintf(STDERR_FILENO, "%s: %s\r\n", shell, strerror(errno));
        _exit(127);
    }
    fcntl(t->fd, F_SETFD, FD_CLOEXEC);
    /* A program that doesn't read must not stop the editor */
    fcntl(t->fd, F_SETFL, fcntl(t->fd, F_GETFL) | O_NONBLOCK);
    return t;
}

int term_ended(struct term *t)
{
    if (t->pid > 0 && waitpid(t->pid, NULL, WNOHANG) != 0)
        t->pid = 0;
    return t->pid == 0;
}

void term_close(struct term *t)
{
    if (t->fd >= 0)
        close(t->fd);               /* SIGHUP to the shell */
    /* So as not to leave a zombie; if it takes longer, init will see to it */
    for (int i = 0; i < 20 && !term_ended(t); i++)
        usleep(10000);
    free(t->other);
    free(t->cells);
    free(t);
}

int term_fd(const struct term *t)
{
    return t->fd;
}

int term_read(struct term *t)
{
    static unsigned char buf[4096];

    /* Not for ever: whoever writes without a pause mustn't keep the keys waiting */
    for (int i = 0; i < 16; i++) {
        ssize_t n = read(t->fd, buf, sizeof(buf));

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && errno == EAGAIN)
            return 1;
        if (n <= 0)
            return 0;
        for (ssize_t k = 0; k < n; k++)
            put_byte(t, buf[k]);
    }
    return 1;
}

void term_send(struct term *t, const char *s, int n)
{
    char buf[512];

    while (n > 0) {
        int k = n < (int) sizeof(buf) ? n : (int) sizeof(buf);

        memcpy(buf, s, k);
        /* Arrows, Home and End are ESC O x for the programs that ask for it */
        for (int i = 0; t->app_keys && i + 2 < k; i++)
            if (buf[i] == 0x1B && buf[i + 1] == '[' && buf[i + 2] != '\0' && strchr("ABCDHF", buf[i + 2]) != NULL)
                buf[i + 1] = 'O';
        if (write(t->fd, buf, k) < 0 && errno != EINTR)
            return;
        s += k;
        n -= k;
    }
}

void term_resize(struct term *t, int rows, int cols)
{
    struct winsize ws = { 0 };
    struct cell *cells, *other = NULL;
    int skip;

    rows = rows > 0 ? rows : 1;
    cols = cols > 0 ? cols : 1;
    if (rows == t->rows && cols == t->cols)
        return;
    cells = malloc(rows * cols * sizeof(*cells));
    if (t->other != NULL)
        other = malloc(rows * cols * sizeof(*cells));
    if (cells == NULL || (t->other != NULL && other == NULL)) {
        free(cells);
        free(other);
        return;
    }
    /* The row of the cursor stays: if there are fewer, those at the top go */
    skip = t->c.y >= rows ? t->c.y - rows + 1 : 0;
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            int in = y + skip < t->rows && x < t->cols, from = (y + skip) * t->cols + x;

            cells[y * cols + x] = in ? t->cells[from] : blank;
            if (other != NULL)
                other[y * cols + x] = in ? t->other[from] : blank;
        }
    }
    free(t->cells);
    free(t->other);
    t->cells = cells;
    t->other = other;
    t->rows = rows;
    t->cols = cols;
    t->top = 0;
    t->bottom = rows - 1;
    t->saved.x = clamp(t->saved.x, 0, cols - 1);
    t->saved.y = clamp(t->saved.y - skip, 0, rows - 1);
    move_to(t, t->c.x, t->c.y - skip);
    if (t->fd >= 0) {
        ws.ws_row = (unsigned short) rows;
        ws.ws_col = (unsigned short) cols;
        ioctl(t->fd, TIOCSWINSZ, &ws);
    }
}

/* ------------------------------------------------------------------ drawing */

/* base: 30 for the text, 40 for the background */
static int color_code(char *buf, size_t size, int c, int base)
{
    if (c == DEFAULT)
        return 0;
    if (c & RGB)
        return snprintf(buf, size, ";%d;2;%d;%d;%d", base + 8, c >> 16 & 255, c >> 8 & 255, c & 255);
    if (c < 16)
        return snprintf(buf, size, ";%d", c < 8 ? base + c : base + 60 + c - 8);
    return snprintf(buf, size, ";%d;5;%d", base + 8, c);
}

static int utf8(char *buf, unsigned c)
{
    int n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;

    if (n == 1) {
        buf[0] = (char) c;
        return 1;
    }
    for (int i = n - 1; i > 0; i--, c >>= 6)
        buf[i] = (char) (0x80 | (c & 0x3F));
    buf[0] = (char) (0xF00 >> n | c);
    return n;
}

void term_draw(const struct term *t, int row, void (*add)(void *to, const char *s, int n), void *to)
{
    struct cell pen = blank;
    char buf[80];

    if (row >= t->rows)
        return;
    for (int x = 0; x < t->cols; x++) {
        const struct cell *c = row_of(t, row) + x;

        if (c->fg != pen.fg || c->bg != pen.bg || c->attr != pen.attr) {
            int n = snprintf(buf, sizeof(buf), "\033[0%s%s%s", c->attr & BOLD ? ";1" : "",
                             c->attr & UNDERLINE ? ";4" : "", c->attr & REVERSE ? ";7" : "");

            n += color_code(buf + n, sizeof(buf) - n, c->fg, 30);
            n += color_code(buf + n, sizeof(buf) - n, c->bg, 40);
            buf[n++] = 'm';
            add(to, buf, n);
            pen = *c;
        }
        add(to, buf, utf8(buf, c->ch));
    }
    add(to, "\033[0m", 4);
}

int term_cursor(const struct term *t, int *row, int *col)
{
    *row = t->c.y;
    *col = t->c.x;
    return !t->hidden;
}

/* ------------------------------------------------------------------ self-test */

static char drawn[1024];
static int drawn_len;

static void add_drawn(void *to, const char *s, int n)
{
    (void) to;
    if (drawn_len + n < (int) sizeof(drawn)) {
        memcpy(drawn + drawn_len, s, n);
        drawn_len += n;
        drawn[drawn_len] = '\0';
    }
}

static void feed(struct term *t, const char *s)
{
    while (*s)
        put_byte(t, (unsigned char) *s++);
}

/* The rows, without colors and the spaces at their end, each one followed by | */
static const char *rows_of(const struct term *t)
{
    drawn_len = 0;
    drawn[0] = '\0';
    for (int y = 0; y < t->rows; y++) {
        int w = t->cols;
        char buf[4];

        while (w > 0 && row_of(t, y)[w - 1].ch == ' ')
            w--;
        for (int x = 0; x < w; x++)
            add_drawn(NULL, buf, utf8(buf, row_of(t, y)[x].ch));
        add_drawn(NULL, "|", 1);
    }
    return drawn;
}

int term_self_test(void)
{
    /* On a new screen of 4 rows and 8 columns: what is written, what is seen */
    static const char *const cases[][2] = {
        { "ab\r\ncd", "ab|cd|||" },
        { "12345678", "12345678||||" },
        { "123456789", "12345678|9|||" },
        { "1\r\n2\r\n3\r\n4\r\n5", "2|3|4|5|" },
        { "abc\b\bX\tY", "aXc    Y||||" },
        { "a\xc3\xa8\xe2\x82\xac.\xff", "a\xc3\xa8\xe2\x82\xac.?||||" },
        { "abcdef\033[3G\033[K", "ab||||" },
        { "abcdef\033[3G\033[2P", "abef||||" },
        { "abcdef\033[3G\033[2@", "ab  cdef||||" },
        { "abcdef\033[3G\033[2X", "ab  ef||||" },
        { "1\r\n2\r\n3\r\n4\033[2;3r\033[2H\033[M", "1|3||4|" },
        { "1\r\n2\r\n3\r\n4\033[2;3r\033[2H\033M", "1||2|4|" },
        { "1\r\n2\r\n3\r\n4\033[2;3r\033[3H\nx", "1|3|x|4|" },
        { "1\r\n2\r\n3\r\n4\033[2;2H\033[1J", "||3|4|" },
        { "1\r\n2\r\n3\r\n4\033[2;1H\033[L", "1||2|3|" },
        { "abc\0337\033[4;8Hz\0338d", "abcd|||       z|" },
        { "\033]0;title\007a\033]0;title\033\\b\033(0qx\033(Bq", "ab\xe2\x94\x80\xe2\x94\x82q||||" },
        { "main\033[?1049h\033[Hother", "other||||" },
        { "main\033[?1049hother\033[2J\033[?1049l!", "main!||||" },
        { "\033[?7l123456789", "12345679||||" },
        { "\033[99;99H\033[A\033[99Dx\033[>1;2mc\033[2 qd", "||xcd||" },
    };
    struct term *t;
    int bad = 0;

#define EXPECT(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); bad = 1; } } while (0)
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        t = term_new(4, 8);
        if (t == NULL)
            return 1;
        feed(t, cases[i][0]);
        if (strcmp(rows_of(t), cases[i][1]) != 0) {
            printf("FAIL terminal %u: %s, expected %s\n", i, rows_of(t), cases[i][1]);
            bad = 1;
        }
        term_close(t);
    }
    t = term_new(2, 6);
    if (t == NULL)
        return 1;
    feed(t, "a\033[1;31mb\033[0;38;5;200;44mc\033[mde");
    drawn_len = 0;
    term_draw(t, 0, add_drawn, NULL);
    EXPECT(strcmp(drawn, "a\033[0;1;31mb\033[0;38;5;200;44mc\033[0mde \033[0m") == 0);
    feed(t, "\033[6n");
    EXPECT(strcmp(t->reply, "\033[1;6R") == 0);
    /* Smaller: the cursor stays in sight. Bigger: room below and on the right */
    feed(t, "\r\nlast");
    term_resize(t, 1, 4);
    EXPECT(strcmp(rows_of(t), "last|") == 0 && t->c.y == 0 && t->c.x == 3);
    term_resize(t, 3, 9);
    feed(t, "\r\nnew line");
    EXPECT(strcmp(rows_of(t), "last|new line||") == 0);
    term_close(t);
    return bad;
}
