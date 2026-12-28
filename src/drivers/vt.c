#include <drivers/vt.h>
#include <drivers/vga.h>
#include <libs/print.h>
#include <libs/string.h>

#define NPARAMS     16
#define DEF_FG      7
#define DEF_BG      0

/* The largest screen, as cells: 2560x1600 pixels */
#define MAX_COLS    320
#define MAX_ROWS    100

enum vt_state { ST_NORMAL, ST_ESC, ST_CSI, ST_SKIP };

/* ANSI color index (red = 1, green = 2, blue = 4) to VGA (blue = 1, green = 2, red = 4) */
static const uint8_t ansi_to_vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

/* What the screen should show, cols cells per row, and what the display was last told to draw */
static uint16_t cells[MAX_COLS * MAX_ROWS];
static uint16_t shown[MAX_COLS * MAX_ROWS];
static int cols, rows;
static const struct vt_display *display;
static int suspended;               /* a program owns the screen */
/* Rows that may differ between the two, none if dirty_first > dirty_last */
static int dirty_first, dirty_last;
/* The cursor on the display */
static struct {
    int x, y, visible;
} drawn;

/* Rows that moved since the last flush: only a hint, what is left to draw is found by comparing */
static struct {
    int first, last, lines;
} moved;

static int cx, cy;
static int wrap_pending;
static int top, bottom;             /* scroll region, inclusive */
static int autowrap = 1, cursor_visible = 1;
static int fg = DEF_FG, bg = DEF_BG;    /* 0-15 in ANSI order */
static int bold, reverse;
static uint8_t attr = 0x07;

static struct {
    int x, y, fg, bg, bold, reverse;
} saved;

static enum vt_state state;

/* UTF-8 sequence being decoded: continuation bytes still expected, code point so far,
 * smallest code point its length may encode (longer forms are rejected) */
static int utf_need;
static uint32_t utf_cp, utf_min;

/* Code points of the CP437 glyphs 0x80-0xFF, the font of the VGA text mode */
static const uint16_t cp437_high[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,
    0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,
    0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4,
    0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248,
    0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};
static int params[NPARAMS];
static int nparams;
static int private_mode;            /* CSI ? ... */
static void (*reply_fn)(const char *s);

static void update_attr(void)
{
    int f = fg, b = bg;

    if (bold && f < 8)
        f += 8;
    if (reverse) {
        int t = f;

        f = b;
        b = t;
    }
    attr = (uint8_t) ((ansi_to_vga[b & 7] | (b & 8)) << 4 | (ansi_to_vga[f & 7] | (f & 8)));
}

static void touch(int first, int last)
{
    dirty_first = MIN(dirty_first, first);
    dirty_last = MAX(dirty_last, last);
}

static void fill_cells(int from, int to)
{
    uint16_t blank = VGA_CELL(' ', attr);

    if (from < to)
        touch(from / cols, (to - 1) / cols);

    for (int i = from; i < to; i++)
        cells[i] = blank;
}

static void note_scroll(int first, int last, int n)
{
    if (moved.first != first || moved.last != last)
        moved.lines = 0;
    moved.first = first;
    moved.last = last;
    moved.lines += n;
}

/* Moves rows [first, last] up by n inside them, blanking the bottom ones */
static void scroll_up(int first, int last, int n)
{
    if (n <= 0)
        return;
    if (n > last - first + 1)
        n = last - first + 1;
    touch(first, last);
    note_scroll(first, last, n);
    memmove(cells + first * cols, cells + (first + n) * cols,
            (size_t) (last - first + 1 - n) * cols * 2);
    fill_cells((last - n + 1) * cols, (last + 1) * cols);
}

static void scroll_down(int first, int last, int n)
{
    if (n <= 0)
        return;
    if (n > last - first + 1)
        n = last - first + 1;
    touch(first, last);
    note_scroll(first, last, -n);
    memmove(cells + (first + n) * cols, cells + first * cols,
            (size_t) (last - first + 1 - n) * cols * 2);
    fill_cells(first * cols, (first + n) * cols);
}

static void line_feed(void)
{
    if (cy == bottom)
        scroll_up(top, bottom, 1);
    else if (cy < rows - 1)
        cy++;
}

static void reverse_index(void)
{
    if (cy == top)
        scroll_down(top, bottom, 1);
    else if (cy > 0)
        cy--;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void move_to(int x, int y)
{
    cx = clamp(x, 0, cols - 1);
    cy = clamp(y, 0, rows - 1);
    wrap_pending = 0;
}

static void reset(void)
{
    fg = DEF_FG;
    bg = DEF_BG;
    bold = reverse = 0;
    update_attr();
    top = 0;
    bottom = rows - 1;
    autowrap = 1;
    cursor_visible = 1;
    state = ST_NORMAL;
    utf_need = 0;
    saved.x = saved.y = 0;
    saved.fg = DEF_FG;
    saved.bg = DEF_BG;
    saved.bold = saved.reverse = 0;
    fill_cells(0, rows * cols);
    move_to(0, 0);
}

/* Lets the display move what it has already drawn */
static void flush_scroll(void)
{
    int n = moved.lines, height = moved.last - moved.first + 1, kept = height - (n < 0 ? -n : n);
    uint16_t *start = &shown[moved.first * cols];

    moved.lines = 0;
    if (kept <= 0 || display->scroll(moved.first, moved.last, n))
        return;
    if (n > 0)
        memmove(start, start + n * cols, (size_t) kept * cols * 2);
    else
        memmove(start - n * cols, start, (size_t) kept * cols * 2);
}

/* Draws the cells that changed since the last time, then the cursor */
static void flush(void)
{
    int scrolls = moved.lines != 0 && display->scroll != NULL;

    if (suspended)
        return;
    if (display->soft_cursor && drawn.visible &&
        (!cursor_visible || drawn.x != cx || drawn.y != cy || scrolls)) {
        /* Take it away: draw what is under it */
        display->draw(drawn.x, drawn.y, 1, &shown[drawn.y * cols + drawn.x]);
        drawn.visible = 0;
    }
    if (scrolls)
        flush_scroll();
    moved.lines = 0;
    for (int y = dirty_first; y <= dirty_last; y++) {
        uint16_t *want = &cells[y * cols], *have = &shown[y * cols];

        for (int x = 0; x < cols; x++) {
            int start = x;

            while (x < cols && want[x] != have[x]) {
                have[x] = want[x];
                x++;
            }
            if (x == start)
                continue;
            display->draw(start, y, x - start, &want[start]);
            if (y == drawn.y && drawn.x >= start && drawn.x < x)
                drawn.visible = 0;
        }
    }
    dirty_first = rows;
    dirty_last = -1;
    if (drawn.x != cx || drawn.y != cy || drawn.visible != cursor_visible) {
        display->cursor(cx, cy, cursor_visible, cells[cy * cols + cx]);
        drawn.x = cx;
        drawn.y = cy;
        drawn.visible = cursor_visible;
    }
}

/* The display shows none of the cells: draws all of them */
static void redraw(void)
{
    if (suspended)
        return;
    display->clear();
    moved.lines = 0;
    for (int i = 0; i < rows * cols; i++)
        shown[i] = (uint16_t) ~cells[i];
    drawn.x = drawn.y = 0;
    drawn.visible = -1;
    touch(0, rows - 1);
    flush();
}

void vt_init(const struct vt_display *d)
{
    display = d;
    cols = d->cols;
    rows = d->rows;
    reset();
    redraw();
}

void vt_set_display(const struct vt_display *d)
{
    int old_cols = cols, old_rows = rows, skip;
    uint16_t blank = VGA_CELL(' ', 0x07);

    display = d;
    cols = clamp(d->cols, 1, MAX_COLS);
    rows = clamp(d->rows, 1, MAX_ROWS);
    if (cols != old_cols || rows != old_rows) {
        /* The text stays at the top left; its last lines matter more than the first ones */
        skip = MAX(cy - (rows - 1), 0);
        memcpy(shown, cells, sizeof(shown));
        for (int y = 0; y < rows; y++)
            for (int x = 0; x < cols; x++)
                cells[y * cols + x] = x < old_cols && y + skip < old_rows ?
                                      shown[(y + skip) * old_cols + x] : blank;
        top = 0;
        bottom = rows - 1;
        move_to(cx, cy - skip);
        saved.x = clamp(saved.x, 0, cols - 1);
        saved.y = clamp(saved.y - skip, 0, rows - 1);
    }
    dirty_first = rows;
    dirty_last = -1;
    redraw();
}

void vt_suspend(int on)
{
    if (on == suspended)
        return;
    suspended = on;
    redraw();
}

int vt_suspended(void)
{
    return suspended;
}

void vt_get_size(int *c, int *r)
{
    *c = cols;
    *r = rows;
}

void vt_set_reply(void (*reply)(const char *s))
{
    reply_fn = reply;
}

static void put_char(uint8_t c)
{
    if (wrap_pending) {
        wrap_pending = 0;
        if (autowrap) {
            cx = 0;
            line_feed();
        }
    }
    cells[cy * cols + cx] = VGA_CELL(c, attr);
    touch(cy, cy);
    if (cx == cols - 1)
        wrap_pending = 1;
    else
        cx++;
}

/* Glyph of a code point outside ASCII: CP437 has it, or '?' */
static uint8_t cp437_glyph(uint32_t cp)
{
    if (cp == 0x00B6)
        return 0x14;            /* the font draws U+00B6 and U+00A7 in the control range */
    if (cp == 0x00A7)
        return 0x15;
    for (int i = 0; i < 128; i++)
        if (cp437_high[i] == cp)
            return (uint8_t) (0x80 + i);

    return '?';
}

/*
 * Takes a byte that is part of a UTF-8 sequence (or ends one early) and draws the
 * character once it is complete; malformed input draws '?'. Returns 0 when the byte
 * still has to be handled as a normal character.
 */
static int utf8_feed(uint8_t c)
{
    if (utf_need) {
        if ((c & 0xC0) == 0x80) {
            utf_cp = (utf_cp << 6) | (c & 0x3F);
            if (--utf_need == 0) {
                if (utf_cp < utf_min || utf_cp > 0x10FFFF || (utf_cp >= 0xD800 && utf_cp <= 0xDFFF))
                    put_char('?');
                else if (utf_cp >= 0xA0)    /* C1 controls draw nothing */
                    put_char(cp437_glyph(utf_cp));
            }
            return 1;
        }
        utf_need = 0;
        put_char('?');
        if (c < 0x80)
            return 0;
    }
    if (c >= 0xC2 && c <= 0xDF) {
        utf_need = 1;
        utf_cp = c & 0x1F;
        utf_min = 0x80;
    } else if (c >= 0xE0 && c <= 0xEF) {
        utf_need = 2;
        utf_cp = c & 0x0F;
        utf_min = 0x800;
    } else if (c >= 0xF0 && c <= 0xF4) {
        utf_need = 3;
        utf_cp = c & 0x07;
        utf_min = 0x10000;
    } else {
        put_char('?');          /* stray continuation byte or invalid lead byte */
    }

    return 1;
}

static void save_cursor(void)
{
    saved.x = cx;
    saved.y = cy;
    saved.fg = fg;
    saved.bg = bg;
    saved.bold = bold;
    saved.reverse = reverse;
}

static void restore_cursor(void)
{
    fg = saved.fg;
    bg = saved.bg;
    bold = saved.bold;
    reverse = saved.reverse;
    update_attr();
    move_to(saved.x, saved.y);
}

/* 256 or 24-bit color to the nearest of the 16 */
static int color_256(int n)
{
    if (n < 16)
        return n;
    if (n >= 232)
        return n < 244 ? (n < 238 ? 0 : 8) : (n < 250 ? 7 : 15);
    n -= 16;
    {
        int r = n / 36, g = (n / 6) % 6, b = n % 6;
        int idx = (r >= 3) | ((g >= 3) << 1) | ((b >= 3) << 2);
        int hi = MAX(r, MAX(g, b));

        return idx | (hi >= 5 && idx ? 8 : 0);
    }
}

static int color_rgb(int r, int g, int b)
{
    int idx = (r >= 128) | ((g >= 128) << 1) | ((b >= 128) << 2);
    int hi = MAX(r, MAX(g, b));

    return idx | (hi >= 224 && idx ? 8 : 0) | (hi >= 64 && hi < 128 ? 8 : 0);
}

static void sgr(void)
{
    if (nparams == 0)
        nparams = 1, params[0] = 0;
    for (int i = 0; i < nparams; i++) {
        int p = params[i];

        if (p == 0) {
            fg = DEF_FG;
            bg = DEF_BG;
            bold = reverse = 0;
        } else if (p == 1) {
            bold = 1;
        } else if (p == 22 || p == 2) {
            bold = 0;
        } else if (p == 7) {
            reverse = 1;
        } else if (p == 27) {
            reverse = 0;
        } else if (p >= 30 && p <= 37) {
            fg = p - 30;
        } else if (p == 39) {
            fg = DEF_FG;
        } else if (p >= 40 && p <= 47) {
            bg = p - 40;
        } else if (p == 49) {
            bg = DEF_BG;
        } else if (p >= 90 && p <= 97) {
            fg = p - 90 + 8;
        } else if (p >= 100 && p <= 107) {
            bg = p - 100 + 8;
        } else if ((p == 38 || p == 48) && i + 1 < nparams) {
            int color = -1;

            if (params[i + 1] == 5 && i + 2 < nparams) {
                color = color_256(params[i + 2]);
                i += 2;
            } else if (params[i + 1] == 2 && i + 4 < nparams) {
                color = color_rgb(params[i + 2], params[i + 3], params[i + 4]);
                i += 4;
            }
            if (color >= 0) {
                if (p == 38)
                    fg = color;
                else
                    bg = color;
            }
        }
        /* 4, 5, 24, 25 (underline, blink) and others are ignored */
    }
    update_attr();
}

static void reply(const char *s)
{
    if (reply_fn != NULL)
        reply_fn(s);
}

static int param(int i, int def)
{
    return i < nparams && params[i] > 0 ? params[i] : def;
}

static void erase_display(int mode)
{
    int pos = cy * cols + cx;

    if (mode == 0)
        fill_cells(pos, rows * cols);
    else if (mode == 1)
        fill_cells(0, pos + 1);
    else
        fill_cells(0, rows * cols);
}

static void erase_line(int mode)
{
    int start = cy * cols;

    if (mode == 0)
        fill_cells(start + cx, start + cols);
    else if (mode == 1)
        fill_cells(start, start + cx + 1);
    else
        fill_cells(start, start + cols);
}

static void insert_chars(int n)
{
    uint16_t *line = cells + cy * cols;

    n = clamp(n, 1, cols - cx);
    touch(cy, cy);
    for (int x = cols - 1; x >= cx + n; x--)
        line[x] = line[x - n];
    fill_cells(cy * cols + cx, cy * cols + cx + n);
}

static void delete_chars(int n)
{
    uint16_t *line = cells + cy * cols;

    n = clamp(n, 1, cols - cx);
    touch(cy, cy);
    for (int x = cx; x < cols - n; x++)
        line[x] = line[x + n];
    fill_cells(cy * cols + cols - n, (cy + 1) * cols);
}

static void private_set(int on)
{
    for (int i = 0; i < nparams; i++) {
        if (params[i] == 25)
            cursor_visible = on;
        else if (params[i] == 7)
            autowrap = on;
    }
}

static void csi_dispatch(char final)
{
    char buf[32];
    int n = param(0, 1);

    if (private_mode) {
        if (final == 'h' || final == 'l')
            private_set(final == 'h');
        return;
    }
    switch (final) {
    case 'A':
        move_to(cx, cy >= top && cy - n < top ? top : cy - n);
        break;
    case 'B':
    case 'e':
        move_to(cx, cy <= bottom && cy + n > bottom ? bottom : cy + n);
        break;
    case 'C':
    case 'a':
        move_to(cx + n, cy);
        break;
    case 'D':
        move_to(cx - n, cy);
        break;
    case 'E':
        move_to(0, cy + n);
        break;
    case 'F':
        move_to(0, cy - n);
        break;
    case 'G':
    case '`':
        move_to(n - 1, cy);
        break;
    case 'H':
    case 'f':
        move_to(param(1, 1) - 1, param(0, 1) - 1);
        break;
    case 'd':
        move_to(cx, n - 1);
        break;
    case 'J':
        erase_display(nparams ? params[0] : 0);
        break;
    case 'K':
        erase_line(nparams ? params[0] : 0);
        break;
    case 'X':
        fill_cells(cy * cols + cx, cy * cols + MIN(cx + n, cols));
        break;
    case 'L':
        if (cy >= top && cy <= bottom)
            scroll_down(cy, bottom, n);
        cx = 0;
        wrap_pending = 0;
        break;
    case 'M':
        if (cy >= top && cy <= bottom)
            scroll_up(cy, bottom, n);
        cx = 0;
        wrap_pending = 0;
        break;
    case '@':
        insert_chars(n);
        wrap_pending = 0;
        break;
    case 'P':
        delete_chars(n);
        wrap_pending = 0;
        break;
    case 'S':
        scroll_up(top, bottom, n);
        break;
    case 'T':
        scroll_down(top, bottom, n);
        break;
    case 'r': {
        int t = param(0, 1) - 1, b = param(1, rows) - 1;

        if (t < b && b < rows) {
            top = t;
            bottom = b;
        } else {
            top = 0;
            bottom = rows - 1;
        }
        move_to(0, 0);
        break;
    }
    case 'm':
        sgr();
        break;
    case 's':
        save_cursor();
        break;
    case 'u':
        restore_cursor();
        break;
    case 'n':
        if (nparams && params[0] == 6) {
            ksnprintf(buf, sizeof(buf), "\033[%d;%dR", cy + 1, cx + 1);
            reply(buf);
        } else if (nparams && params[0] == 5) {
            reply("\033[0n");
        }
        break;
    case 'c':
        reply("\033[?1;2c");
        break;
    default:
        break;
    }
}

static void vt_putc(uint8_t c)
{
    if (state == ST_NORMAL && (utf_need || c >= 0x80) && utf8_feed(c))
        return;

    switch (state) {
    case ST_ESC:
        state = ST_NORMAL;
        switch (c) {
        case '[':
            state = ST_CSI;
            nparams = 0;
            private_mode = 0;
            memset(params, 0, sizeof(params));
            return;
        case '7':
            save_cursor();
            return;
        case '8':
            restore_cursor();
            return;
        case 'D':
            line_feed();
            return;
        case 'E':
            cx = 0;
            wrap_pending = 0;
            line_feed();
            return;
        case 'M':
            wrap_pending = 0;
            reverse_index();
            return;
        case 'c':
            reset();
            return;
        case '(':
        case ')':
        case '#':
            /* Character set designations: skip the next byte */
            state = ST_SKIP;
            return;
        default:
            return;
        }
    case ST_SKIP:
        state = ST_NORMAL;
        return;
    case ST_CSI:
        if (c >= '0' && c <= '9') {
            if (nparams == 0)
                nparams = 1;
            if (params[nparams - 1] < 10000)
                params[nparams - 1] = params[nparams - 1] * 10 + (c - '0');
            return;
        }
        if (c == ';' || c == ':') {
            if (nparams == 0)
                nparams = 1;
            if (nparams < NPARAMS)
                params[nparams++] = 0;
            return;
        }
        if (c == '?' || c == '>' || c == '=') {
            private_mode = 1;
            return;
        }
        if (c >= 0x40 && c <= 0x7E) {
            state = ST_NORMAL;
            csi_dispatch((char) c);
            return;
        }
        if (c == 0x1B)
            state = ST_ESC;
        else if (c < 0x20)
            break;      /* control characters act inside sequences too */
        return;
    default:
        break;
    }

    switch (c) {
    case 0x07:
        return;
    case '\b':
        if (cx > 0)
            cx--;
        wrap_pending = 0;
        return;
    case '\t':
        move_to(MIN((cx / 8 + 1) * 8, cols - 1), cy);
        return;
    case '\n':
    case 0x0B:
    case 0x0C:
        wrap_pending = 0;
        line_feed();
        return;
    case '\r':
        cx = 0;
        wrap_pending = 0;
        return;
    case 0x1B:
        state = ST_ESC;
        return;
    case 0x0E:
    case 0x0F:
    case 0x7F:
    case 0x00:
        return;
    default:
        if (c < 0x20)
            return;
        put_char(c);
    }
}

void vt_write(const char *buf, size_t n)
{
    for (size_t i = 0; i < n; i++)
        vt_putc((uint8_t) buf[i]);
    flush();
}

void vt_kputc(uint8_t a, char c)
{
    uint8_t old = attr;

    if (state != ST_NORMAL)
        state = ST_NORMAL;
    attr = a;
    if (c == '\n')
        vt_putc('\r');
    vt_putc((uint8_t) c);
    attr = old;
    flush();
}
