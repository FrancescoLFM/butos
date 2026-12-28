/*
 * texted: a small full-screen text editor for VT100/ANSI terminals.
 *
 *   texted [file]        edit file (created on save if it doesn't exist)
 *   texted --self-test   run the buffer self-checks and exit
 *
 * Keys: arrows, Home/End, PgUp/PgDn, Ctrl+A/Ctrl+E (line start/end),
 * Backspace, Delete, Enter, Tab (spaces to the next tab stop);
 * Ctrl+S save, Ctrl+W save as, Ctrl+O open, Ctrl+Q quit,
 * Ctrl+F find, Ctrl+N find next, Ctrl+G go to line,
 * Ctrl+K cut line (repeat to cut more), Ctrl+U paste,
 * Ctrl+L toggle line numbers, Ctrl+Y language of the colors, Ctrl+R redraw,
 * Ctrl+T a shell in the lower half of the screen, and back to the text.
 *
 * The file is kept as an array of lines; tabs in the file are kept and shown
 * expanded to TAB_STOP columns. The screen is redrawn into one buffer and
 * written at once.
 */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include "syntax.h"
#include "term.h"

#define TAB_STOP    8
#define INDENT      4       /* spaces inserted by Tab */
#undef CTRL
#define CTRL(k)     ((k) & 0x1f)

enum key {
    KEY_BS = 127,
    KEY_LEFT = 1000, KEY_RIGHT, KEY_UP, KEY_DOWN,
    KEY_HOME, KEY_END, KEY_PGUP, KEY_PGDN, KEY_DEL, KEY_F3,
};

struct line {
    char *s;
    int len, cap;
    struct hl_state hl;     /* at its end, if it is one of the first E.colored lines */
};

struct editor {
    struct line *lines;
    int nlines, cap;
    int cx, cy;             /* cursor: byte in line, line */
    int rowoff, coloff;     /* first shown line / column */
    int rows, cols;         /* text area size */
    int numbers;            /* show line numbers */
    int dirty;
    char *filename;
    char msg[160];
    struct line *cut;       /* cut buffer */
    int ncut;
    int last_was_cut;
    char *query;            /* last search */
    int utf_pending;        /* bytes still due of the UTF-8 character being typed */
    enum hl_lang lang;
    int lang_chosen;        /* by the user: not to be guessed */
    int colored;            /* lines that haven't changed since the colors were computed */
    struct term *term;      /* below the text, or NULL */
    int term_rows;
    int term_focus;         /* the keys are for it */
};

static struct editor E;

/*
 * Lines hold UTF-8: a continuation byte belongs to the character before it, the
 * cursor stays on character boundaries and each character takes one column.
 */
#define IS_CONT(c)  (((unsigned char) (c) & 0xC0) == 0x80)
static struct termios orig_tios;
static int raw_on;
static volatile sig_atomic_t resized;

/* ------------------------------------------------------------------ memory */

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL) {
        write(STDERR_FILENO, "texted: out of memory\n", 22);
        exit(1);
    }
    return p;
}

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;

    return memcpy(xrealloc(NULL, n), s, n);
}

/* ------------------------------------------------------------------ buffer */

static void line_reserve(struct line *l, int n)
{
    if (n + 1 > l->cap) {
        l->cap = (n + 1) * 2;
        l->s = xrealloc(l->s, l->cap);
    }
}

static void line_set(struct line *l, const char *s, int n)
{
    line_reserve(l, n);
    memcpy(l->s, s, n);
    l->len = n;
    l->s[n] = '\0';
}

/* The colors have to be computed again from line at on */
static void buf_changed(int at)
{
    if (at < E.colored)
        E.colored = at;
}

static void buf_insert_line(int at, const char *s, int n)
{
    buf_changed(at);
    if (E.nlines == E.cap) {
        E.cap = E.cap ? E.cap * 2 : 64;
        E.lines = xrealloc(E.lines, E.cap * sizeof(*E.lines));
    }
    memmove(&E.lines[at + 1], &E.lines[at], (E.nlines - at) * sizeof(*E.lines));
    memset(&E.lines[at], 0, sizeof(*E.lines));
    line_set(&E.lines[at], s, n);
    E.nlines++;
}

static void buf_delete_line(int at)
{
    buf_changed(at);
    free(E.lines[at].s);
    memmove(&E.lines[at], &E.lines[at + 1], (E.nlines - at - 1) * sizeof(*E.lines));
    E.nlines--;
}

static void buf_clear(void)
{
    while (E.nlines > 0)
        buf_delete_line(E.nlines - 1);
    E.cx = E.cy = E.rowoff = E.coloff = 0;
    E.dirty = 0;
    E.colored = 0;
}

/* Inserts c at the cursor */
static void ed_insert_char(int c)
{
    struct line *l;

    if (E.cy == E.nlines)
        buf_insert_line(E.nlines, "", 0);
    l = &E.lines[E.cy];
    line_reserve(l, l->len + 1);
    memmove(l->s + E.cx + 1, l->s + E.cx, l->len - E.cx + 1);
    l->s[E.cx++] = (char) c;
    l->len++;
    buf_changed(E.cy);
    E.dirty = 1;
}

static void ed_newline(void)
{
    struct line *l;

    if (E.cy == E.nlines) {
        buf_insert_line(E.nlines, "", 0);
    } else {
        l = &E.lines[E.cy];
        buf_insert_line(E.cy + 1, l->s + E.cx, l->len - E.cx);
        l = &E.lines[E.cy];
        l->len = E.cx;
        l->s[l->len] = '\0';
        buf_changed(E.cy);
    }
    E.cy++;
    E.cx = 0;
    E.dirty = 1;
}

/* Backspace */
static void ed_delete_back(void)
{
    struct line *l, *prev;

    if (E.cy == E.nlines) {
        if (E.cy == 0)
            return;
        E.cy--;
        E.cx = E.lines[E.cy].len;
        return;
    }
    l = &E.lines[E.cy];
    if (E.cx > 0) {
        int from = E.cx - 1;

        while (from > 0 && IS_CONT(l->s[from]))
            from--;
        memmove(l->s + from, l->s + E.cx, l->len - E.cx + 1);
        l->len -= E.cx - from;
        E.cx = from;
    } else if (E.cy > 0) {
        prev = &E.lines[E.cy - 1];
        E.cx = prev->len;
        line_reserve(prev, prev->len + l->len);
        memcpy(prev->s + prev->len, l->s, l->len + 1);
        prev->len += l->len;
        buf_delete_line(E.cy);
        E.cy--;
    } else {
        return;
    }
    buf_changed(E.cy);
    E.dirty = 1;
}

/* Delete */
static void ed_delete_fwd(void)
{
    if (E.cy >= E.nlines)
        return;
    if (E.cx == E.lines[E.cy].len && E.cy + 1 >= E.nlines)
        return;
    if (E.cx < E.lines[E.cy].len) {
        E.cx++;
        while (E.cx < E.lines[E.cy].len && IS_CONT(E.lines[E.cy].s[E.cx]))
            E.cx++;
    } else {
        E.cy++;
        E.cx = 0;
    }
    ed_delete_back();
}

static void cut_clear(void)
{
    for (int i = 0; i < E.ncut; i++)
        free(E.cut[i].s);
    free(E.cut);
    E.cut = NULL;
    E.ncut = 0;
}

/* Ctrl+K: cut the current line, appending to the cut buffer if the previous key cut too */
static void ed_cut_line(void)
{
    struct line *l;

    if (E.cy >= E.nlines)
        return;
    if (!E.last_was_cut)
        cut_clear();
    E.cut = xrealloc(E.cut, (E.ncut + 1) * sizeof(*E.cut));
    l = &E.cut[E.ncut++];
    memset(l, 0, sizeof(*l));
    line_set(l, E.lines[E.cy].s, E.lines[E.cy].len);
    buf_delete_line(E.cy);
    E.cx = 0;
    E.dirty = 1;
}

/* Ctrl+U: paste the cut lines above the cursor line */
static void ed_paste(void)
{
    for (int i = 0; i < E.ncut; i++)
        buf_insert_line(E.cy++, E.cut[i].s, E.cut[i].len);
    E.cx = 0;
    if (E.ncut)
        E.dirty = 1;
}

/* ------------------------------------------------------------------ files */

static int file_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char *buf = NULL;
    size_t cap = 0;
    int c, n = 0;

    buf_clear();
    if (f == NULL)
        return errno == ENOENT ? 0 : -1;
    for (;;) {
        c = getc(f);
        if (c == EOF && n == 0)
            break;
        if (c == EOF || c == '\n') {
            if (n > 0 && buf[n - 1] == '\r')
                n--;
            buf_insert_line(E.nlines, buf ? buf : "", n);
            n = 0;
            if (c == EOF)
                break;
            continue;
        }
        if ((size_t) n + 1 >= cap) {
            cap = cap ? cap * 2 : 128;
            buf = xrealloc(buf, cap);
        }
        buf[n++] = (char) c;
    }
    free(buf);
    if (ferror(f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static long file_save(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    long total = 0;

    if (fd < 0)
        return -1;
    for (int i = 0; i < E.nlines; i++) {
        struct line *l = &E.lines[i];

        line_reserve(l, l->len + 1);
        l->s[l->len] = '\n';
        if (write(fd, l->s, l->len + 1) != l->len + 1) {
            l->s[l->len] = '\0';
            close(fd);
            return -1;
        }
        l->s[l->len] = '\0';
        total += l->len + 1;
    }
    if (close(fd) < 0)
        return -1;
    E.dirty = 0;
    return total;
}

/* ------------------------------------------------------------------ terminal */

static void raw_off(void)
{
    if (raw_on) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_tios);
        raw_on = 0;
    }
}

static void screen_reset(void)
{
    /* clear, home, cursor visible, normal attributes */
    write(STDOUT_FILENO, "\x1b[0m\x1b[2J\x1b[H\x1b[?25h", 18);
}

static void die(const char *what)
{
    raw_off();
    screen_reset();
    perror(what);
    exit(1);
}

static void raw_enable(void)
{
    struct termios t;

    if (tcgetattr(STDIN_FILENO, &orig_tios) < 0)
        die("texted: tcgetattr");
    t = orig_tios;
    t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    t.c_oflag &= ~OPOST;
    t.c_cflag |= CS8;
    t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &t) < 0)
        die("texted: tcsetattr");
    raw_on = 1;
}

static void window_size(void)
{
    struct winsize ws;
    int rows = 25, cols = 80;

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 2 && ws.ws_col > 10) {
        rows = ws.ws_row;
        cols = ws.ws_col;
    }
    rows -= 2;              /* status bar + message line */
    E.term_rows = E.term ? rows / 2 : 0;
    E.rows = rows - E.term_rows;
    E.cols = cols;
    if (E.term)
        term_resize(E.term, E.term_rows, E.cols);
}

/* Reads one byte with a short timeout; -1 if none */
static int read_byte_timeout(void)
{
    struct termios t, saved;
    unsigned char c;
    int n;

    tcgetattr(STDIN_FILENO, &saved);
    t = saved;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 1;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    n = (int) read(STDIN_FILENO, &c, 1);
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    return n == 1 ? c : -1;
}

static void set_msg(const char *fmt, ...);
static void refresh(void);
static void cmd_close_terminal(void);

/*
 * Waits for a key, and meanwhile keeps the terminal up to date. Returns 0 if it
 * was closed: the key may not be there yet.
 */
static int wait_key(void)
{
    for (;;) {
        struct pollfd p[2] = { { STDIN_FILENO, POLLIN, 0 }, { E.term ? term_fd(E.term) : -1, POLLIN, 0 } };
        int n;

        if (resized) {
            resized = 0;
            window_size();
            write(STDOUT_FILENO, "\x1b[2J", 4);
            refresh();
        }
        n = poll(p, E.term ? 2 : 1, E.term ? 1000 : -1);
        if (n < 0 && errno != EINTR && errno != EAGAIN)
            die("texted: poll");
        if (n > 0 && E.term && p[1].revents) {
            if (!term_read(E.term)) {
                cmd_close_terminal();
                refresh();
                return 0;
            }
            if (E.utf_pending == 0)
                refresh();
        } else if (n == 0 && E.term && term_ended(E.term)) {
            cmd_close_terminal();
            refresh();
            return 0;
        }
        if (n > 0 && p[0].revents)
            return 1;
    }
}

static int read_key(void)
{
    unsigned char c;
    int a, b, d;
    ssize_t n;

    do {
        while (!wait_key())
            ;
        n = read(STDIN_FILENO, &c, 1);
        if (n == 0) {               /* the terminal is gone */
            raw_off();
            exit(1);
        }
        if (n < 0 && errno != EINTR && errno != EAGAIN)
            die("texted: read");
    } while (n != 1);
    if (c != 0x1b)
        return c == 8 ? KEY_BS : c;
    if ((a = read_byte_timeout()) < 0)
        return 0x1b;
    if (a == 'O') {
        b = read_byte_timeout();
        switch (b) {
        case 'H': return KEY_HOME;
        case 'F': return KEY_END;
        case 'R': return KEY_F3;
        default: return 0x1b;
        }
    }
    if (a != '[')
        return 0x1b;
    b = read_byte_timeout();
    if (b >= '0' && b <= '9') {
        int num = b - '0';

        while ((d = read_byte_timeout()) >= '0' && d <= '9')
            num = num * 10 + d - '0';
        if (d == ';') {     /* modifiers: skip to the final byte */
            while ((d = read_byte_timeout()) >= 0 && !isalpha(d) && d != '~')
                ;
            if (d >= 'A' && d <= 'D') {     /* e.g. Ctrl+arrow: plain arrow */
                static const int arrows[] = { KEY_UP, KEY_DOWN, KEY_RIGHT, KEY_LEFT };

                return arrows[d - 'A'];
            }
        }
        if (d != '~')
            return 0x1b;
        switch (num) {
        case 1: case 7: return KEY_HOME;
        case 4: case 8: return KEY_END;
        case 3: return KEY_DEL;
        case 5: return KEY_PGUP;
        case 6: return KEY_PGDN;
        case 13: return KEY_F3;
        default: return 0x1b;
        }
    }
    switch (b) {
    case 'A': return KEY_UP;
    case 'B': return KEY_DOWN;
    case 'C': return KEY_RIGHT;
    case 'D': return KEY_LEFT;
    case 'H': return KEY_HOME;
    case 'F': return KEY_END;
    default: return 0x1b;
    }
}

/* ------------------------------------------------------------------ output */

struct abuf {
    char *b;
    int len, cap;
};

static void ab_add(struct abuf *ab, const char *s, int n)
{
    if (ab->len + n > ab->cap) {
        ab->cap = (ab->len + n) * 2;
        ab->b = xrealloc(ab->b, ab->cap);
    }
    memcpy(ab->b + ab->len, s, n);
    ab->len += n;
}

static void ab_puts(struct abuf *ab, const char *s)
{
    ab_add(ab, s, (int) strlen(s));
}

static void set_msg(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(E.msg, sizeof(E.msg), fmt, ap);
    va_end(ap);
}

/* Screen column of byte cx in line l */
static int col_of(const struct line *l, int cx)
{
    int rx = 0;

    for (int i = 0; i < cx && i < l->len; i++) {
        if (l->s[i] == '\t')
            rx += TAB_STOP - rx % TAB_STOP;
        else if (!IS_CONT(l->s[i]))
            rx++;
    }
    return rx;
}

/* Byte index in line l closest to screen column rx */
static int cx_of(const struct line *l, int rx)
{
    int cur = 0, i;

    for (i = 0; i < l->len; i++) {
        int w = l->s[i] == '\t' ? TAB_STOP - cur % TAB_STOP : 1;

        if (IS_CONT(l->s[i]))
            continue;
        if (cur + w > rx)
            break;
        cur += w;
    }
    return i;
}

static int gutter_width(void)
{
    int w = 1, n = E.nlines > 0 ? E.nlines : 1;

    if (!E.numbers)
        return 0;
    while (n >= 10) {
        n /= 10;
        w++;
    }
    return (w < 3 ? 3 : w) + 1;
}

static int text_cols(void)
{
    int c = E.cols - gutter_width();

    return c > 1 ? c : 1;
}

static void scroll(void)
{
    int rx = E.cy < E.nlines ? col_of(&E.lines[E.cy], E.cx) : 0;
    int tc = text_cols();

    if (E.cy < E.rowoff)
        E.rowoff = E.cy;
    if (E.cy >= E.rowoff + E.rows)
        E.rowoff = E.cy - E.rows + 1;
    if (rx < E.coloff)
        E.coloff = rx;
    if (rx >= E.coloff + tc)
        E.coloff = rx - tc + 1;
}

/* The colors of the first n lines, as far as the lines after them need */
static void color_upto(int n)
{
    if (E.colored == 0 && !E.lang_chosen)
        E.lang = hl_detect(E.filename, E.nlines ? E.lines[0].s : "", E.nlines ? E.lines[0].len : 0);
    for (; E.colored < n && E.colored < E.nlines; E.colored++) {
        struct line *l = &E.lines[E.colored];
        struct hl_state st = { 0, 0 };

        l->hl = hl_line(E.lang, E.colored ? l[-1].hl : st, l->s, l->len, NULL);
    }
}

/*
 * Names of the 16 of every terminal: the terminals of the desktop have for these the
 * colors of gtexted (ports/recipes/butos-theme/theme.py)
 */
static const char *colors[HL_CLASSES] = {
    [HL_NORMAL] = "\x1b[0m", [HL_COMMENT] = "\x1b[0;90m", [HL_STRING] = "\x1b[0;32m",
    [HL_NUMBER] = "\x1b[0;95m", [HL_KEYWORD] = "\x1b[0;91m", [HL_TYPE] = "\x1b[0;33m",
    [HL_PREPROC] = "\x1b[0;35m", [HL_NAME] = "\x1b[0;36m", [HL_LABEL] = "\x1b[0;1m",
};

static void draw_rows(struct abuf *ab)
{
    int gw = gutter_width(), tc = text_cols();
    unsigned char *cls = NULL;
    char num[32];

    color_upto(E.rowoff + E.rows);

    for (int y = 0; y < E.rows; y++) {
        int i = y + E.rowoff;

        if (gw) {
            if (i < E.nlines)
                snprintf(num, sizeof(num), "\x1b[2m%*d \x1b[0m", gw > 12 ? 11 : gw - 1, (i + 1) % 100000000);
            else
                snprintf(num, sizeof(num), "%*s", gw, "");
            ab_puts(ab, num);
        }
        if (i >= E.nlines) {
            ab_puts(ab, "~");
        } else {
            struct line *l = &E.lines[i];
            int rx = 0, shown = 0, emit = 0, color = HL_NORMAL;
            struct hl_state st = { 0, 0 };

            cls = xrealloc(cls, l->len);
            hl_line(E.lang, i ? l[-1].hl : st, l->s, l->len, cls);
            for (int j = 0; j < l->len && (shown < tc || emit); j++) {
                unsigned char c = (unsigned char) l->s[j];
                int w = c == '\t' ? TAB_STOP - rx % TAB_STOP : 1;

                /* the rest of a UTF-8 character goes out only if its first byte did */
                if (IS_CONT(c)) {
                    if (emit)
                        ab_add(ab, (char *) &c, 1);
                    continue;
                }
                emit = 0;
                if (shown >= tc)
                    break;
                if (c >= 0x80 && rx >= E.coloff)
                    emit = 1;
                if (cls[j] != color && rx + w > E.coloff) {
                    color = cls[j];
                    ab_puts(ab, colors[color]);
                }

                for (int k = 0; k < w && shown < tc; k++, rx++) {
                    if (rx < E.coloff)
                        continue;
                    if (c == '\t') {
                        ab_add(ab, " ", 1);
                    } else if (c < 32 || c == 127) {
                        char ctl[12];

                        snprintf(ctl, sizeof(ctl), "\x1b[7m%c", c == 127 ? '?' : c + '@');
                        ab_puts(ab, ctl);
                        ab_puts(ab, colors[color]);
                    } else {
                        ab_add(ab, (char *) &c, 1);
                    }
                    shown++;
                }
            }
            if (color != HL_NORMAL)
                ab_puts(ab, colors[HL_NORMAL]);
        }
        ab_puts(ab, "\x1b[K\r\n");
    }
    free(cls);
}

static void draw_status(struct abuf *ab)
{
    char left[128], right[80];
    int ll, rl;

    snprintf(left, sizeof(left), " %.60s%s - %d lines", E.filename ? E.filename : "[No name]",
             E.dirty ? " [modified]" : "", E.nlines);
    snprintf(right, sizeof(right), "%s  Ln %d, Col %d ",
             hl_lang_name(E.lang), E.cy + 1, E.cy < E.nlines ? col_of(&E.lines[E.cy], E.cx) + 1 : 1);
    ll = (int) strlen(left);
    rl = (int) strlen(right);
    /* The position is always there, unless it's all there is room for */
    if (ll > E.cols - rl)
        ll = E.cols > rl ? E.cols - rl : 0;
    ab_puts(ab, "\x1b[7m");
    ab_add(ab, left, ll);
    for (int i = ll; i < E.cols; i++) {
        if (E.cols - i == rl) {
            ab_add(ab, right, rl);
            break;
        }
        ab_add(ab, " ", 1);
    }
    ab_puts(ab, "\x1b[0m\r\n");
}

static void add_term(void *ab, const char *s, int n)
{
    ab_add(ab, s, n);
}

static void draw_terminal(struct abuf *ab)
{
    for (int y = 0; y < E.term_rows; y++) {
        term_draw(E.term, y, add_term, ab);
        ab_puts(ab, "\r\n");
    }
}

static void draw_message(struct abuf *ab)
{
    ab_add(ab, E.msg, (int) strlen(E.msg) < E.cols ? (int) strlen(E.msg) : E.cols);
    ab_puts(ab, "\x1b[K");
}

static void refresh(void)
{
    struct abuf ab = { NULL, 0, 0 };
    char pos[48];
    int rx, row, col;

    scroll();
    ab_puts(&ab, "\x1b[?25l\x1b[H");
    draw_rows(&ab);
    draw_status(&ab);
    draw_terminal(&ab);
    draw_message(&ab);
    rx = E.cy < E.nlines ? col_of(&E.lines[E.cy], E.cx) : 0;
    snprintf(pos, sizeof(pos), "\x1b[%d;%dH\x1b[?25h", E.cy - E.rowoff + 1, rx - E.coloff + gutter_width() + 1);
    if (E.term_focus) {
        pos[0] = '\0';
        if (term_cursor(E.term, &row, &col))
            snprintf(pos, sizeof(pos), "\x1b[%d;%dH\x1b[?25h", E.rows + 2 + row, col + 1);
    }
    ab_puts(&ab, pos);
    write(STDOUT_FILENO, ab.b, ab.len);
    free(ab.b);
}

/*
 * Reads a line on the message bar. callback (if any) is called after every
 * key with the current text. Returns NULL on Esc.
 */
static char *prompt(const char *fmt, const char *init, void (*callback)(char *, int))
{
    size_t cap = 128, len = 0;
    char *buf = xrealloc(NULL, cap);

    buf[0] = '\0';
    if (init != NULL) {
        len = strlen(init);
        if (len + 1 > cap)
            buf = xrealloc(buf, cap = len + 1);
        memcpy(buf, init, len + 1);
    }
    for (;;) {
        int c;

        set_msg(fmt, buf);
        refresh();
        c = read_key();
        if (c == KEY_DEL || c == KEY_BS || c == CTRL('h')) {
            while (len > 0 && IS_CONT(buf[len - 1]))
                len--;
            if (len > 0)
                len--;
            buf[len] = '\0';
        } else if (c == 0x1b || c == CTRL('c') || c == CTRL('q')) {
            set_msg("");
            if (callback)
                callback(buf, c);
            free(buf);
            return NULL;
        } else if (c == '\r' || c == '\n') {
            set_msg("");
            if (callback)
                callback(buf, c);
            return buf;
        } else if (c == CTRL('u')) {
            len = 0;
            buf[0] = '\0';
        } else if (c >= 32 && c < 256 && c != 127) {
            if (len + 2 > cap)
                buf = xrealloc(buf, cap *= 2);
            buf[len++] = (char) c;
            buf[len] = '\0';
        }
        if (callback)
            callback(buf, c);
    }
}

/* ------------------------------------------------------------------ commands */

static void cmd_save_as(void);

static void cmd_save(void)
{
    long n;

    if (E.filename == NULL) {
        cmd_save_as();
        return;
    }
    n = file_save(E.filename);
    if (n < 0)
        set_msg("Can't save %s: %s", E.filename, strerror(errno));
    else
        set_msg("%ld bytes written to %s", n, E.filename);
}

static void cmd_save_as(void)
{
    char *name = prompt("Save as: %s  (Esc cancels)", E.filename, NULL);

    if (name == NULL || name[0] == '\0') {
        free(name);
        set_msg("Save cancelled");
        return;
    }
    free(E.filename);
    E.filename = name;
    buf_changed(0);         /* another name, maybe another language */
    cmd_save();
}

/* Asks y/n; returns 1 for yes */
static int confirm(const char *question)
{
    for (;;) {
        int c;

        set_msg("%s (y/n)", question);
        refresh();
        c = read_key();
        if (c == 'y' || c == 'Y')
            return 1;
        if (c == 'n' || c == 'N' || c == 0x1b || c == CTRL('c'))
            return 0;
    }
}

static void cmd_open(void)
{
    char *name;

    if (E.dirty && !confirm("Discard unsaved changes?")) {
        set_msg("");
        return;
    }
    name = prompt("Open: %s  (Esc cancels)", NULL, NULL);
    if (name == NULL || name[0] == '\0') {
        free(name);
        set_msg("");
        return;
    }
    if (file_load(name) < 0)
        set_msg("Can't open %s: %s", name, strerror(errno));
    else
        set_msg("%s: %d lines", name, E.nlines);
    free(E.filename);
    E.filename = name;
    E.lang_chosen = 0;
    buf_changed(0);
}

/* The next language; after the last one, that of the file */
static void cmd_language(void)
{
    if (!E.lang_chosen) {
        E.lang_chosen = 1;
        E.lang = LANG_NONE;
    } else if (++E.lang == LANG_COUNT) {
        E.lang_chosen = 0;
    }
    buf_changed(0);
    color_upto(0);
    set_msg("Colors: %s%s", hl_lang_name(E.lang), E.lang_chosen ? "" : " (automatic)");
}

/* Searches from the position after (cy, cx) in direction dir; moves the cursor */
static int find_from(const char *q, int dir)
{
    int y = E.cy, x = E.cx;

    if (q == NULL || q[0] == '\0' || E.nlines == 0)
        return 0;
    for (int n = 0; n <= E.nlines; n++) {
        struct line *l;
        char *m = NULL;

        if (y >= E.nlines)
            y = 0;
        l = &E.lines[y];
        if (dir > 0) {
            int start = n == 0 ? x + 1 : 0;

            if (start <= l->len)
                m = strstr(l->s + start, q);
        } else {
            int end = n == 0 ? x : l->len;

            for (char *p = l->s; (p = strstr(p, q)) != NULL && p - l->s < end; p++)
                m = p;
        }
        if (m != NULL) {
            E.cy = y;
            E.cx = (int) (m - l->s);
            return 1;
        }
        y += dir;
        if (y < 0)
            y = E.nlines - 1;
        if (y >= E.nlines)
            y = 0;
    }
    return 0;
}

static int find_saved_cx, find_saved_cy, find_saved_rowoff, find_saved_coloff;

static void find_callback(char *q, int key)
{
    if (key == 0x1b || key == CTRL('c') || key == CTRL('q')) {
        E.cx = find_saved_cx;
        E.cy = find_saved_cy;
        E.rowoff = find_saved_rowoff;
        E.coloff = find_saved_coloff;
        return;
    }
    if (key == '\r' || key == '\n')
        return;
    if (key == KEY_DOWN || key == KEY_RIGHT || key == CTRL('n'))
        find_from(q, 1);
    else if (key == KEY_UP || key == KEY_LEFT)
        find_from(q, -1);
    else {
        /* incremental: search again from where the search started */
        E.cx = find_saved_cx - 1;
        E.cy = find_saved_cy;
        if (!find_from(q, 1)) {
            E.cx = find_saved_cx;
            E.cy = find_saved_cy;
        }
    }
}

static void cmd_find(void)
{
    char *q;

    find_saved_cx = E.cx;
    find_saved_cy = E.cy;
    find_saved_rowoff = E.rowoff;
    find_saved_coloff = E.coloff;
    q = prompt("Find: %s  (arrows: prev/next, Enter: done, Esc: cancel)", NULL, find_callback);
    if (q == NULL)
        return;
    free(E.query);
    E.query = q;
}

static void cmd_find_next(void)
{
    if (E.query == NULL || E.query[0] == '\0') {
        cmd_find();
        return;
    }
    if (!find_from(E.query, 1))
        set_msg("Not found: %s", E.query);
    else
        set_msg("");
}

static void cmd_goto(void)
{
    char *s = prompt("Go to line: %s", NULL, NULL);
    long n;

    if (s == NULL)
        return;
    n = strtol(s, NULL, 10);
    free(s);
    if (n < 1)
        n = 1;
    if (n > E.nlines)
        n = E.nlines;
    E.cy = n > 0 ? (int) n - 1 : 0;
    E.cx = 0;
    E.rowoff = E.cy > E.rows / 2 ? E.cy - E.rows / 2 : 0;
}

#define HELP "^S save ^Q quit ^O open ^F find ^G goto ^K cut ^U paste ^T terminal ^Y colors"

/* Opens the terminal, in the directory of the file, or gives it the keys */
static void cmd_terminal(void)
{
    if (E.term == NULL) {
        char *dir = E.filename ? xstrdup(E.filename) : NULL, *slash = dir ? strrchr(dir, '/') : NULL;

        if (E.rows < 4) {
            free(dir);
            set_msg("The screen is too small for a terminal");
            return;
        }
        if (slash != NULL)
            slash[slash == dir ? 1 : 0] = '\0';
        E.term = term_open(E.rows / 2, E.cols, slash ? dir : NULL);
        free(dir);
        if (E.term == NULL) {
            set_msg("Can't open a terminal: %s", strerror(errno));
            return;
        }
        window_size();
    }
    E.term_focus = 1;
    set_msg("Terminal: ^T goes back to the text, \"exit\" closes it");
}

static void cmd_close_terminal(void)
{
    term_close(E.term);
    E.term = NULL;
    if (E.term_focus)
        set_msg(HELP);
    E.term_focus = 0;
    window_size();
}

/* What is typed goes to the terminal as it is, up to Ctrl+T */
static void terminal_keys(void)
{
    struct pollfd p = { STDIN_FILENO, POLLIN, 0 };
    char buf[256];
    int n = 0;

    if (!wait_key())
        return;
    do {
        ssize_t r = read(STDIN_FILENO, &buf[n], 1);

        if (r == 0) {
            raw_off();
            exit(1);
        }
        if (r < 0)
            break;
        if (buf[n] == CTRL('t')) {
            E.term_focus = 0;
            set_msg(HELP);
            break;
        }
        n++;
    } while (n < (int) sizeof(buf) && poll(&p, 1, 0) > 0);
    term_send(E.term, buf, n);
}

static void move_cursor(int key)
{
    struct line *l = E.cy < E.nlines ? &E.lines[E.cy] : NULL;
    int rx;

    switch (key) {
    case KEY_LEFT:
        if (l && E.cx > 0) {
            E.cx--;
            while (E.cx > 0 && IS_CONT(l->s[E.cx]))
                E.cx--;
        } else if (E.cy > 0) {
            E.cy--;
            E.cx = E.lines[E.cy].len;
        }
        return;
    case KEY_RIGHT:
        if (l && E.cx < l->len) {
            E.cx++;
            while (E.cx < l->len && IS_CONT(l->s[E.cx]))
                E.cx++;
        } else if (l && E.cy + 1 < E.nlines) {
            E.cy++;
            E.cx = 0;
        }
        return;
    case KEY_HOME:
        E.cx = 0;
        return;
    case KEY_END:
        E.cx = l ? l->len : 0;
        return;
    default:
        break;
    }
    /* vertical moves keep the screen column */
    rx = l ? col_of(l, E.cx) : 0;
    switch (key) {
    case KEY_UP:
        if (E.cy > 0)
            E.cy--;
        break;
    case KEY_DOWN:
        if (E.cy + 1 < E.nlines)
            E.cy++;
        break;
    case KEY_PGUP:
        E.cy = E.cy > E.rows ? E.cy - E.rows : 0;
        E.rowoff = E.rowoff > E.rows ? E.rowoff - E.rows : 0;
        break;
    case KEY_PGDN:
        E.cy += E.rows;
        E.rowoff += E.rows;
        if (E.cy >= E.nlines)
            E.cy = E.nlines > 0 ? E.nlines - 1 : 0;
        if (E.rowoff > E.cy)
            E.rowoff = E.cy;
        break;
    }
    E.cx = E.cy < E.nlines ? cx_of(&E.lines[E.cy], rx) : 0;
}

/* Returns 0 to quit */
static int process_key(void)
{
    int c = read_key();
    int cut = 0;

    switch (c) {
    case CTRL('q'):
        if (E.dirty && !confirm("Unsaved changes: quit anyway?")) {
            set_msg("");
            break;
        }
        return 0;
    case CTRL('s'):
        cmd_save();
        break;
    case CTRL('w'):
        cmd_save_as();
        break;
    case CTRL('o'):
        cmd_open();
        break;
    case CTRL('f'):
        cmd_find();
        break;
    case CTRL('n'):
    case KEY_F3:
        cmd_find_next();
        break;
    case CTRL('g'):
        cmd_goto();
        break;
    case CTRL('k'):
        ed_cut_line();
        cut = 1;
        break;
    case CTRL('u'):
        ed_paste();
        break;
    case CTRL('l'):
        E.numbers = !E.numbers;
        break;
    case CTRL('t'):
        cmd_terminal();
        break;
    case CTRL('y'):
        cmd_language();
        break;
    case CTRL('r'):
        window_size();
        write(STDOUT_FILENO, "\x1b[2J", 4);
        break;
    case CTRL('a'):
        move_cursor(KEY_HOME);
        break;
    case CTRL('e'):
        move_cursor(KEY_END);
        break;
    case '\r':
    case '\n':
        ed_newline();
        break;
    case KEY_BS:
        ed_delete_back();
        break;
    case KEY_DEL:
    case CTRL('d'):
        ed_delete_fwd();
        break;
    case '\t': {
        int rx = E.cy < E.nlines ? col_of(&E.lines[E.cy], E.cx) : 0;

        do
            ed_insert_char(' ');
        while (++rx % INDENT);
        break;
    }
    case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN:
    case KEY_HOME: case KEY_END: case KEY_PGUP: case KEY_PGDN:
        move_cursor(c);
        break;
    case 0x1b:
        break;
    default:
        if (c >= 32 && c < 256 && c != 127)
            ed_insert_char(c);
        break;
    }
    /* No redraw in the middle of a UTF-8 character */
    if (c >= 0xC2 && c <= 0xF4)
        E.utf_pending = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    else if (E.utf_pending > 0 && IS_CONT(c) && c < 256)
        E.utf_pending--;
    else
        E.utf_pending = 0;
    E.last_was_cut = cut;
    return 1;
}

/* ------------------------------------------------------------------ self-test */

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static void type(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n')
            ed_newline();
        else if (*s == '\b')
            ed_delete_back();
        else
            ed_insert_char((unsigned char) *s);
    }
}

static int self_test(void)
{
    char path[64];
    FILE *f;
    char buf[64];

    E.rows = 23;
    E.cols = 80;
    buf_clear();
    type("hello\nworld");
    CHECK(E.nlines == 2 && strcmp(E.lines[0].s, "hello") == 0 && strcmp(E.lines[1].s, "world") == 0);
    CHECK(E.cy == 1 && E.cx == 5);
    E.cx = 0;
    ed_delete_back();       /* joins the lines */
    CHECK(E.nlines == 1 && strcmp(E.lines[0].s, "helloworld") == 0 && E.cx == 5);
    ed_newline();
    CHECK(E.nlines == 2 && strcmp(E.lines[1].s, "world") == 0 && E.cy == 1 && E.cx == 0);
    ed_delete_fwd();
    CHECK(strcmp(E.lines[1].s, "orld") == 0);
    E.cy = 0;
    E.cx = 5;
    ed_delete_fwd();        /* joins with the next line */
    CHECK(E.nlines == 1 && strcmp(E.lines[0].s, "helloorld") == 0);
    type("\b\b\b\b");
    CHECK(strcmp(E.lines[0].s, "horld") == 0 && E.cx == 1);

    /* cut and paste */
    buf_clear();
    type("a\nb\nc\nd");
    E.cy = 1;
    E.last_was_cut = 0;
    ed_cut_line();
    E.last_was_cut = 1;
    ed_cut_line();
    CHECK(E.nlines == 2 && strcmp(E.lines[1].s, "d") == 0 && E.ncut == 2);
    E.cy = 0;
    ed_paste();
    CHECK(E.nlines == 4 && strcmp(E.lines[0].s, "b") == 0 && strcmp(E.lines[1].s, "c") == 0 &&
          strcmp(E.lines[2].s, "a") == 0);

    /* tabs: columns */
    buf_clear();
    type("\tx");
    CHECK(col_of(&E.lines[0], 1) == TAB_STOP && col_of(&E.lines[0], 2) == TAB_STOP + 1);
    CHECK(cx_of(&E.lines[0], 3) == 0 && cx_of(&E.lines[0], TAB_STOP) == 1);

    /* UTF-8: one column per character, the cursor moves and deletes whole characters */
    buf_clear();
    type("a\xc3\xa8\xe2\x82\xac" "b");         /* a, e grave, euro sign, b */
    CHECK(E.lines[0].len == 7 && col_of(&E.lines[0], 7) == 4 && col_of(&E.lines[0], 3) == 2);
    CHECK(cx_of(&E.lines[0], 1) == 1 && cx_of(&E.lines[0], 2) == 3 && cx_of(&E.lines[0], 3) == 6);
    move_cursor(KEY_LEFT);
    move_cursor(KEY_LEFT);
    CHECK(E.cx == 3);
    move_cursor(KEY_LEFT);
    CHECK(E.cx == 1);
    move_cursor(KEY_RIGHT);
    CHECK(E.cx == 3);
    ed_delete_fwd();                                /* the euro sign */
    CHECK(strcmp(E.lines[0].s, "a\xc3\xa8" "b") == 0 && E.cx == 3);
    ed_delete_back();                               /* the e grave */
    CHECK(strcmp(E.lines[0].s, "ab") == 0 && E.cx == 1);

    /* search */
    buf_clear();
    type("one two\nthree two\nfour");
    E.cy = 0;
    E.cx = 0;
    CHECK(find_from("two", 1) && E.cy == 0 && E.cx == 4);
    CHECK(find_from("two", 1) && E.cy == 1 && E.cx == 6);
    CHECK(find_from("two", 1) && E.cy == 0 && E.cx == 4);       /* wraps */
    CHECK(find_from("two", -1) && E.cy == 1 && E.cx == 6);
    CHECK(!find_from("nothere", 1));

    failures += term_self_test();

    /* colors: what a change leaves to compute again, and what comes out of it */
    failures += hl_self_test();
    buf_clear();
    free(E.filename);
    E.filename = xstrdup("a.c");
    type("int a; /*\nint b;\nint c;");
    color_upto(2);
    CHECK(E.lang == LANG_C && E.colored == 2 && E.lines[1].hl.mode != 0);
    color_upto(100);
    CHECK(E.colored == 3 && E.lines[2].hl.mode != 0);
    E.cy = 1;
    E.cx = 0;
    type("*/");
    CHECK(E.colored == 1);
    color_upto(100);
    CHECK(E.colored == 3 && E.lines[0].hl.mode != 0 && E.lines[1].hl.mode == 0 && E.lines[2].hl.mode == 0);
    E.cx = 0;
    ed_delete_back();
    CHECK(E.colored == 0 && E.nlines == 2);
    free(E.filename);
    E.filename = NULL;
    buf_clear();
    type("#!/bin/sh");
    color_upto(1);
    CHECK(E.lang == LANG_SH);

    /* thousands of lines, save and reload */
    buf_clear();
    for (int i = 0; i < 5000; i++) {
        snprintf(buf, sizeof(buf), "line %d", i);
        buf_insert_line(E.nlines, buf, (int) strlen(buf));
    }
    E.cy = 4999;
    E.rowoff = 0;
    scroll();
    CHECK(E.rowoff == 4999 - E.rows + 1);
    snprintf(path, sizeof(path), "%s/texted%d.txt", access("/tmp", W_OK) == 0 ? "/tmp" : ".", (int) getpid());
    {
        long expect = 0;

        for (int i = 0; i < E.nlines; i++)
            expect += E.lines[i].len + 1;
        CHECK(file_save(path) == expect && !E.dirty);
    }
    CHECK(file_load(path) == 0 && E.nlines == 5000 && strcmp(E.lines[4321].s, "line 4321") == 0);
    f = fopen(path, "r");
    CHECK(f != NULL && fgets(buf, sizeof(buf), f) && strcmp(buf, "line 0\n") == 0);
    if (f)
        fclose(f);
    unlink(path);
    buf_clear();
    CHECK(file_load("/nonexistent/texted") != 0 || E.nlines == 0);

    printf("texted self-test: %s\n", failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}

/* ------------------------------------------------------------------ main */

static void on_winch(int sig)
{
    (void) sig;
    resized = 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--self-test") == 0)
        return self_test();
    if (argc > 1 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("usage: %s [file]\n"
               "  ^S save  ^W save as  ^O open  ^Q quit  ^F find  ^N next  ^G go to line\n"
               "  ^K cut line  ^U paste  ^L line numbers  ^A/^E line start/end\n"
               "  ^T terminal, and back to the text (\"exit\" closes it)\n"
               "  ^Y language of the colors (C, shell, assembly; from the name of the file)\n", argv[0]);
        return 0;
    }
    if (argc > 2) {
        fprintf(stderr, "usage: %s [file]\n", argv[0]);
        return 2;
    }
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fprintf(stderr, "%s: standard input and output must be a terminal\n", argv[0]);
        return 1;
    }
    if (argc == 2) {
        E.filename = xstrdup(argv[1]);
        if (file_load(argv[1]) < 0) {
            perror(argv[1]);
            return 1;
        }
    }
    /* On the console of butos (init says it's a vt100) that gray is too dark */
    if (getenv("TERM") == NULL || strcmp(getenv("TERM"), "vt100") == 0) {
        colors[HL_COMMENT] = "\x1b[0;36m";
        colors[HL_NAME] = "\x1b[0;96m";
    }
    window_size();
    signal(SIGWINCH, on_winch);
    raw_enable();
    set_msg(HELP);
    write(STDOUT_FILENO, "\x1b[2J", 4);
    for (int go_on = 1; go_on;) {
        if (E.utf_pending == 0)
            refresh();
        if (E.term_focus)
            terminal_keys();
        else
            go_on = process_key();
    }
    if (E.term)
        term_close(E.term);
    raw_off();
    screen_reset();
    return 0;
}
