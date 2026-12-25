#include <drivers/vt.h>
#include <drivers/vga.h>
#include <libs/print.h>
#include <libs/string.h>

#define NPARAMS     16
#define DEF_FG      7
#define DEF_BG      0

enum vt_state { ST_NORMAL, ST_ESC, ST_CSI, ST_SKIP };

/* ANSI color index (red = 1, green = 2, blue = 4) to VGA (blue = 1, green = 2, red = 4) */
static const uint8_t ansi_to_vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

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

static void fill_cells(int from, int to)
{
    uint16_t blank = VGA_CELL(' ', attr);

    for (int i = from; i < to; i++)
        VGA_TEXT[i] = blank;
}

/* Moves rows [first, last] up by n inside them, blanking the bottom ones */
static void scroll_up(int first, int last, int n)
{
    if (n <= 0)
        return;
    if (n > last - first + 1)
        n = last - first + 1;
    memmove((void *) (VGA_TEXT + first * VGA_COLS), (void *) (VGA_TEXT + (first + n) * VGA_COLS),
            (size_t) (last - first + 1 - n) * VGA_COLS * 2);
    fill_cells((last - n + 1) * VGA_COLS, (last + 1) * VGA_COLS);
}

static void scroll_down(int first, int last, int n)
{
    if (n <= 0)
        return;
    if (n > last - first + 1)
        n = last - first + 1;
    memmove((void *) (VGA_TEXT + (first + n) * VGA_COLS), (void *) (VGA_TEXT + first * VGA_COLS),
            (size_t) (last - first + 1 - n) * VGA_COLS * 2);
    fill_cells(first * VGA_COLS, (first + n) * VGA_COLS);
}

static void line_feed(void)
{
    if (cy == bottom)
        scroll_up(top, bottom, 1);
    else if (cy < VGA_ROWS - 1)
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
    cx = clamp(x, 0, VGA_COLS - 1);
    cy = clamp(y, 0, VGA_ROWS - 1);
    wrap_pending = 0;
}

static void reset(void)
{
    fg = DEF_FG;
    bg = DEF_BG;
    bold = reverse = 0;
    update_attr();
    top = 0;
    bottom = VGA_ROWS - 1;
    autowrap = 1;
    cursor_visible = 1;
    state = ST_NORMAL;
    saved.x = saved.y = 0;
    saved.fg = DEF_FG;
    saved.bg = DEF_BG;
    saved.bold = saved.reverse = 0;
    fill_cells(0, VGA_ROWS * VGA_COLS);
    move_to(0, 0);
}

void vt_init(void)
{
    reset();
    vga_cursor_move(0, 0);
    vga_cursor_show(1);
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
    VGA_TEXT[cy * VGA_COLS + cx] = VGA_CELL(c, attr);
    if (cx == VGA_COLS - 1)
        wrap_pending = 1;
    else
        cx++;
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
    int pos = cy * VGA_COLS + cx;

    if (mode == 0)
        fill_cells(pos, VGA_ROWS * VGA_COLS);
    else if (mode == 1)
        fill_cells(0, pos + 1);
    else
        fill_cells(0, VGA_ROWS * VGA_COLS);
}

static void erase_line(int mode)
{
    int start = cy * VGA_COLS;

    if (mode == 0)
        fill_cells(start + cx, start + VGA_COLS);
    else if (mode == 1)
        fill_cells(start, start + cx + 1);
    else
        fill_cells(start, start + VGA_COLS);
}

static void insert_chars(int n)
{
    volatile uint16_t *line = VGA_TEXT + cy * VGA_COLS;

    n = clamp(n, 1, VGA_COLS - cx);
    for (int x = VGA_COLS - 1; x >= cx + n; x--)
        line[x] = line[x - n];
    fill_cells(cy * VGA_COLS + cx, cy * VGA_COLS + cx + n);
}

static void delete_chars(int n)
{
    volatile uint16_t *line = VGA_TEXT + cy * VGA_COLS;

    n = clamp(n, 1, VGA_COLS - cx);
    for (int x = cx; x < VGA_COLS - n; x++)
        line[x] = line[x + n];
    fill_cells(cy * VGA_COLS + VGA_COLS - n, (cy + 1) * VGA_COLS);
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
        fill_cells(cy * VGA_COLS + cx, cy * VGA_COLS + MIN(cx + n, VGA_COLS));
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
        int t = param(0, 1) - 1, b = param(1, VGA_ROWS) - 1;

        if (t < b && b < VGA_ROWS) {
            top = t;
            bottom = b;
        } else {
            top = 0;
            bottom = VGA_ROWS - 1;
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
        move_to(MIN((cx / 8 + 1) * 8, VGA_COLS - 1), cy);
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

static void sync_cursor(void)
{
    vga_cursor_move(cx, cy);
    vga_cursor_show(cursor_visible);
}

void vt_write(const char *buf, size_t n)
{
    for (size_t i = 0; i < n; i++)
        vt_putc((uint8_t) buf[i]);
    sync_cursor();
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
    sync_cursor();
}
