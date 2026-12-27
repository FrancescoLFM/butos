/*
 * Interactive line editor (termios raw mode + VT100 sequences), history,
 * tab completion and prompt expansion.
 *
 * The line is drawn on a single terminal row and scrolls horizontally
 * when it doesn't fit, so wrapping behaviour of the terminal never matters.
 */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <time.h>
#include <dirent.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

int lineedit_interrupted;

/* ------------------------------------------------------------------ history */

static char **hist;
static int nhist, histcap, histbase = 1;

static int hist_max(void)
{
    const char *s = getvar("HISTSIZE");
    int n = s != NULL ? atoi(s) : 500;

    return n > 0 ? n : 500;
}

void history_add(const char *line)
{
    size_t n = strlen(line);

    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        n--;
    if (n == 0)
        return;
    if (nhist > 0 && strlen(hist[nhist - 1]) == n && strncmp(hist[nhist - 1], line, n) == 0)
        return;
    if (nhist >= hist_max()) {
        free(hist[0]);
        memmove(hist, hist + 1, sizeof(char *) * (size_t) (nhist - 1));
        nhist--;
        histbase++;
    }
    if (nhist == histcap) {
        histcap = histcap ? histcap * 2 : 64;
        hist = xrealloc(hist, sizeof(char *) * (size_t) histcap);
    }
    hist[nhist++] = xstrndup(line, n);
}

static char *history_path(void)
{
    const char *f = getvar("HISTFILE");
    const char *home = getvar("HOME");
    struct str s;

    if (f != NULL)
        return *f ? xstrdup(f) : NULL;
    if (home == NULL)
        return NULL;
    str_init(&s);
    str_adds(&s, home);
    str_adds(&s, "/.sh_history");
    str_cstr(&s);
    return str_release(&s);
}

void history_load(void)
{
    char *path = history_path();
    char buf[1024];
    struct str line;
    int fd;
    ssize_t n;

    if (path == NULL)
        return;
    fd = open(path, O_RDONLY);
    free(path);
    if (fd < 0)
        return;
    str_init(&line);
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                str_cstr(&line);
                history_add(line.s);
                line.len = 0;
            } else {
                str_addc(&line, buf[i]);
            }
        }
    }
    str_free(&line);
    close(fd);
}

void history_save(void)
{
    char *path = history_path();
    int fd;

    if (path == NULL || nhist == 0) {
        free(path);
        return;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    free(path);
    if (fd < 0)
        return;
    for (int i = 0; i < nhist; i++) {
        (void) !write(fd, hist[i], strlen(hist[i]));
        (void) !write(fd, "\n", 1);
    }
    close(fd);
}

void history_list(void)
{
    for (int i = 0; i < nhist; i++)
        outfmt(&out1, "%5d  %s\n", histbase + i, hist[i]);
}

/* ------------------------------------------------------------------ prompt */

static void add_protected(struct str *o, const char *s)
{
    for (; *s; s++) {
        if (*s == '$' || *s == '`' || *s == '\\')
            str_addc(o, '\\');
        str_addc(o, *s);
    }
}

static void add_cwd(struct str *o, int base)
{
    char buf[1024];
    const char *pwd = getvar("PWD");
    const char *home = getvar("HOME");
    size_t hl;

    if (pwd == NULL || pwd[0] != '/')
        pwd = getcwd(buf, sizeof(buf)) ? buf : "?";
    hl = home ? strlen(home) : 0;
    if (home != NULL && hl > 1 && strncmp(pwd, home, hl) == 0 && (pwd[hl] == '\0' || pwd[hl] == '/')) {
        if (base && pwd[hl] == '\0') {
            str_addc(o, '~');
            return;
        }
        if (!base) {
            str_addc(o, '~');
            add_protected(o, pwd + hl);
            return;
        }
    }
    if (base) {
        const char *slash = strrchr(pwd, '/');

        add_protected(o, slash && slash[1] ? slash + 1 : pwd);
        return;
    }
    add_protected(o, pwd);
}

char *prompt_expand(const char *ps)
{
    struct str o;
    char buf[256];
    char *res;
    time_t now;
    struct tm tm;

    str_init(&o);
    for (const char *p = ps; *p; p++) {
        if (*p != '\\' || p[1] == '\0') {
            str_addc(&o, *p);
            continue;
        }
        p++;
        switch (*p) {
        case 'u': {
            const char *u = getvar("USER");
            struct passwd *pw;

            if (u == NULL && (pw = getpwuid(geteuid())) != NULL)
                u = pw->pw_name;
            add_protected(&o, u ? u : "?");
            break;
        }
        case 'h':
        case 'H':
            if (gethostname(buf, sizeof(buf)) < 0)
                strcpy(buf, "butos");
            buf[sizeof(buf) - 1] = '\0';
            if (*p == 'h' && strchr(buf, '.') != NULL)
                *strchr(buf, '.') = '\0';
            add_protected(&o, buf);
            break;
        case 'w':
        case 'W':
            add_cwd(&o, *p == 'W');
            break;
        case '$':
            str_adds(&o, geteuid() == 0 ? "#" : "\\$");
            break;
        case 'n':
            str_addc(&o, '\n');
            break;
        case 'r':
            str_addc(&o, '\r');
            break;
        case 'a':
            str_addc(&o, '\a');
            break;
        case 'e':
            str_addc(&o, 033);
            break;
        case 's':
            str_adds(&o, SH_NAME);
            break;
        case 'v':
        case 'V':
            str_adds(&o, "1.0");
            break;
        case 'j':
            str_fmt(&o, "%d", jobs_count());
            break;
        case '!':
            str_fmt(&o, "%d", histbase + nhist);
            break;
        case '#':
            str_fmt(&o, "%d", nhist + 1);
            break;
        case 't':
        case 'T':
        case 'A':
        case '@':
        case 'd':
            now = time(NULL);
            localtime_r(&now, &tm);
            if (*p == 't')
                strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
            else if (*p == 'T')
                strftime(buf, sizeof(buf), "%I:%M:%S", &tm);
            else if (*p == 'A')
                strftime(buf, sizeof(buf), "%H:%M", &tm);
            else if (*p == '@')
                strftime(buf, sizeof(buf), "%I:%M %p", &tm);
            else
                strftime(buf, sizeof(buf), "%a %b %d", &tm);
            str_adds(&o, buf);
            break;
        case '[':
            str_addc(&o, '\001');
            break;
        case ']':
            str_addc(&o, '\002');
            break;
        case '\\':
            str_adds(&o, "\\\\");
            break;
        case '0': case '1': case '2': case '3':
            if (p[1] >= '0' && p[1] <= '7' && p[2] >= '0' && p[2] <= '7') {
                str_addc(&o, ((p[0] - '0') << 6) | ((p[1] - '0') << 3) | (p[2] - '0'));
                p += 2;
                break;
            }
            /* fall through */
        default:
            str_addc(&o, '\\');
            str_addc(&o, *p);
        }
    }
    str_cstr(&o);
    res = expand_prompt_str(o.s);
    str_free(&o);
    return res;
}

/* Visible width: \001..\002 regions and ESC sequences don't count */
int prompt_visible_len(const char *p)
{
    int n = 0, hidden = 0;

    for (; *p; p++) {
        if (*p == '\001') {
            hidden = 1;
        } else if (*p == '\002') {
            hidden = 0;
        } else if (*p == '\033') {
            if (p[1] == '[') {
                p += 2;
                while (*p && !(*p >= '@' && *p <= '~'))
                    p++;
                if (*p == '\0')
                    break;
            } else if (p[1]) {
                p++;
            }
        } else if (!hidden && ((unsigned char) *p & 0xc0) != 0x80) {
            n++;
        }
    }
    return n;
}

/* ------------------------------------------------------------------ terminal */

static struct termios saved_tio;
static int tio_saved;

void term_save(void)
{
    if (tcgetattr(0, &saved_tio) == 0)
        tio_saved = 1;
}

void term_restore(void)
{
    if (tio_saved)
        tcsetattr(0, TCSADRAIN, &saved_tio);
}

static int term_cols(void)
{
    struct winsize ws;
    const char *c = getvar("COLUMNS");

    if (c != NULL && atoi(c) > 10)
        return atoi(c);
    if (ioctl(2, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 10)
        return ws.ws_col;
    return 80;
}

/* ------------------------------------------------------------------ editor */

struct ed {
    char *b;
    size_t len, cap, pos;
    size_t off;             /* first visible character */
    const char *prompt;     /* last line of the prompt */
    int plen;
    int cols;
    struct str o;           /* output batch */
    char *kill;             /* kill buffer (Ctrl+Y) */
    int last_tab;
    char u[4];              /* UTF-8 character being typed, inserted once complete */
    int ulen, uneed;
};

/*
 * The buffer holds UTF-8: positions stay on character boundaries (a continuation
 * byte belongs to the character before it) and each character is one column.
 */
static int is_cont(char c)
{
    return ((unsigned char) c & 0xC0) == 0x80;
}

static size_t char_prev(const struct ed *e, size_t p)
{
    if (p > 0)
        p--;
    while (p > 0 && is_cont(e->b[p]))
        p--;
    return p;
}

static size_t char_next(const struct ed *e, size_t p)
{
    if (p < e->len)
        p++;
    while (p < e->len && is_cont(e->b[p]))
        p++;
    return p;
}

/* Columns taken by b[from, to) */
static int width(const struct ed *e, size_t from, size_t to)
{
    int n = 0;

    for (; from < to; from++)
        if (!is_cont(e->b[from]))
            n++;
    return n;
}

static void ed_flush(struct ed *e)
{
    size_t off = 0;

    while (off < e->o.len) {
        ssize_t n = write(2, e->o.s + off, e->o.len - off);

        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            break;
        }
        off += (size_t) n;
    }
    e->o.len = 0;
}

static void out_prompt_text(struct ed *e, const char *p)
{
    for (; *p; p++)
        if (*p != '\001' && *p != '\002')
            str_addc(&e->o, *p);
}

static void refresh(struct ed *e)
{
    int avail = e->cols - e->plen - 1;
    size_t shown;

    int col;

    if (avail < 8)
        avail = 8;
    /* Scroll so that the cursor is visible, then use the room left at the end */
    if (e->pos < e->off)
        e->off = e->pos;
    while (width(e, e->off, e->pos) > avail)
        e->off = char_next(e, e->off);
    while (e->off > 0 && width(e, char_prev(e, e->off), e->len) <= avail)
        e->off = char_prev(e, e->off);
    shown = e->off;
    for (col = 0; shown < e->len && col < avail; col++)
        shown = char_next(e, shown);
    str_addc(&e->o, '\r');
    out_prompt_text(e, e->prompt);
    str_addn(&e->o, e->b + e->off, shown - e->off);
    str_adds(&e->o, "\033[K\r");
    col = e->plen + width(e, e->off, e->pos);
    if (col > 0)
        str_fmt(&e->o, "\033[%dC", col);
    ed_flush(e);
}

static void ed_grow(struct ed *e, size_t n)
{
    if (e->len + n + 2 > e->cap) {
        while (e->len + n + 2 > e->cap)
            e->cap = e->cap ? e->cap * 2 : 128;
        e->b = xrealloc(e->b, e->cap);
    }
}

static void ed_insert(struct ed *e, const char *s, size_t n)
{
    int fast;

    ed_grow(e, n);
    memmove(e->b + e->pos + n, e->b + e->pos, e->len - e->pos);
    memcpy(e->b + e->pos, s, n);
    e->len += n;
    e->pos += n;
    fast = e->pos == e->len && e->plen + width(e, e->off, e->len) < e->cols - 1;
    if (fast) {
        str_addn(&e->o, s, n);
        ed_flush(e);
    } else {
        refresh(e);
    }
}

static void ed_delete(struct ed *e, size_t from, size_t to, int save)
{
    if (to <= from)
        return;
    if (save) {
        free(e->kill);
        e->kill = xstrndup(e->b + from, to - from);
    }
    memmove(e->b + from, e->b + to, e->len - to);
    e->len -= to - from;
    if (e->pos > to)
        e->pos -= to - from;
    else if (e->pos > from)
        e->pos = from;
    refresh(e);
}

static void ed_set(struct ed *e, const char *s)
{
    size_t n = strlen(s);

    e->len = 0;
    ed_grow(e, n);
    memcpy(e->b, s, n);
    e->len = n;
    e->pos = n;
    e->off = 0;
    refresh(e);
}

enum {
    K_LEFT = 1000, K_RIGHT, K_UP, K_DOWN, K_HOME, K_END, K_DEL, K_PGUP, K_PGDN,
    K_WLEFT, K_WRIGHT, K_WDEL, K_WBDEL, K_INS,
};

static int read_byte(int timeout_ms)
{
    unsigned char c;
    ssize_t n;

    if (timeout_ms >= 0) {
        struct pollfd pfd = { 0, POLLIN, 0 };

        if (poll(&pfd, 1, timeout_ms) <= 0)
            return -2;
    }
    for (;;) {
        n = read(0, &c, 1);
        if (n == 1)
            return c;
        if (n < 0 && errno == EINTR) {
            if (sigint_pending)
                return 3;
            continue;
        }
        return -1;
    }
}

static int read_key(void)
{
    int c = read_byte(-1), d, n = 0, mod = 0;

    if (c != 033)
        return c;
    d = read_byte(100);
    if (d == -2)
        return 033;
    if (d == 'b' || d == 'B')
        return K_WLEFT;
    if (d == 'f' || d == 'F')
        return K_WRIGHT;
    if (d == 'd' || d == 'D')
        return K_WDEL;
    if (d == 127 || d == 8)
        return K_WBDEL;
    if (d != '[' && d != 'O')
        return 0;
    c = read_byte(100);
    while (c >= '0' && c <= '9') {
        n = n * 10 + (c - '0');
        c = read_byte(100);
        if (c == ';') {
            mod = 0;
            c = read_byte(100);
            while (c >= '0' && c <= '9') {
                mod = mod * 10 + (c - '0');
                c = read_byte(100);
            }
        }
    }
    switch (c) {
    case 'A': return K_UP;
    case 'B': return K_DOWN;
    case 'C': return mod >= 3 ? K_WRIGHT : K_RIGHT;
    case 'D': return mod >= 3 ? K_WLEFT : K_LEFT;
    case 'H': return K_HOME;
    case 'F': return K_END;
    case '~':
        switch (n) {
        case 1: case 7: return K_HOME;
        case 4: case 8: return K_END;
        case 2: return K_INS;
        case 3: return K_DEL;
        case 5: return K_PGUP;
        case 6: return K_PGDN;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ completion */

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

static void add_match(struct strv *m, const char *s)
{
    for (int i = 0; i < m->n; i++)
        if (strcmp(m->v[i], s) == 0)
            return;
    strv_add(m, xstrdup(s));
}

static void complete_commands(const char *prefix, struct strv *m)
{
    size_t pl = strlen(prefix);
    const char *path = getvar("PATH");

    for (int i = 0; builtins[i].name != NULL; i++)
        if (strncmp(builtins[i].name, prefix, pl) == 0)
            add_match(m, builtins[i].name);
    if (path == NULL)
        path = "/bin:/usr/bin:/sbin:/usr/sbin";
    while (path != NULL && m->n < 1000) {
        const char *colon = strchr(path, ':');
        char *dir = colon ? xstrndup(path, (size_t) (colon - path)) : xstrdup(path);
        DIR *d = opendir(*dir ? dir : ".");

        if (d != NULL) {
            struct dirent *de;

            while ((de = readdir(d)) != NULL)
                if (de->d_name[0] != '.' && strncmp(de->d_name, prefix, pl) == 0)
                    add_match(m, de->d_name);
            closedir(d);
        }
        free(dir);
        path = colon ? colon + 1 : NULL;
    }
}

/* Files matching word; entries get a trailing '/' if they are directories */
static void complete_files(const char *word, struct strv *m)
{
    const char *slash = strrchr(word, '/');
    char *dir, *shown_dir, *prefix;
    size_t pl;
    DIR *d;

    if (slash != NULL) {
        shown_dir = xstrndup(word, (size_t) (slash - word) + 1);
        prefix = xstrdup(slash + 1);
    } else {
        shown_dir = xstrdup("");
        prefix = xstrdup(word);
    }
    if (shown_dir[0] == '~') {
        const char *home = getvar("HOME");
        struct str s;

        str_init(&s);
        str_adds(&s, home ? home : "");
        str_adds(&s, shown_dir + 1);
        str_cstr(&s);
        dir = str_release(&s);
    } else {
        dir = xstrdup(*shown_dir ? shown_dir : ".");
    }
    pl = strlen(prefix);
    d = opendir(dir);
    if (d != NULL) {
        struct dirent *de;

        while ((de = readdir(d)) != NULL && m->n < 2000) {
            struct str s, full;
            struct stat st;

            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            if (de->d_name[0] == '.' && prefix[0] != '.')
                continue;
            if (strncmp(de->d_name, prefix, pl) != 0)
                continue;
            str_init(&s);
            str_adds(&s, shown_dir);
            str_adds(&s, de->d_name);
            str_init(&full);
            str_adds(&full, dir);
            str_addc(&full, '/');
            str_adds(&full, de->d_name);
            if (stat(str_cstr(&full), &st) == 0 && S_ISDIR(st.st_mode))
                str_addc(&s, '/');
            str_cstr(&s);
            add_match(m, s.s);
            str_free(&s);
            str_free(&full);
        }
        closedir(d);
    }
    free(dir);
    free(shown_dir);
    free(prefix);
}

static void complete(struct ed *e, const char *full_prompt)
{
    size_t start = e->pos, i;
    int cmdpos = 1;
    char *word;
    struct strv m;
    size_t common;

    while (start > 0 && strchr(" \t;|&<>()", e->b[start - 1]) == NULL)
        start--;
    for (i = start; i > 0; i--) {
        char c = e->b[i - 1];

        if (c == ' ' || c == '\t')
            continue;
        cmdpos = strchr(";|&(", c) != NULL;
        break;
    }
    word = xstrndup(e->b + start, e->pos - start);
    strv_init(&m);
    if (cmdpos && strchr(word, '/') == NULL)
        complete_commands(word, &m);
    else
        complete_files(word, &m);
    if (m.n == 0) {
        str_addc(&e->o, '\a');
        ed_flush(e);
        goto out;
    }
    qsort(m.v, (size_t) m.n, sizeof(char *), cmp_str);
    common = strlen(m.v[0]);
    for (int k = 1; k < m.n; k++) {
        size_t j = 0;

        while (j < common && m.v[k][j] == m.v[0][j])
            j++;
        common = j;
    }
    if (common > strlen(word)) {
        ed_insert(e, m.v[0] + strlen(word), common - strlen(word));
        if (m.n == 1 && m.v[0][common - 1] != '/')
            ed_insert(e, " ", 1);
        e->last_tab = 0;
    } else if (m.n == 1) {
        if (m.v[0][common - 1] != '/')
            ed_insert(e, " ", 1);
    } else if (e->last_tab) {
        /* second Tab: list the candidates */
        size_t w = 0;
        int percol, col = 0;

        for (int k = 0; k < m.n; k++) {
            const char *name = strrchr(m.v[k], '/');

            name = name && name[1] ? name + 1 : m.v[k];
            if (strlen(name) > w)
                w = strlen(name);
        }
        w += 2;
        percol = e->cols / (int) w;
        if (percol < 1)
            percol = 1;
        str_addc(&e->o, '\n');
        for (int k = 0; k < m.n; k++) {
            const char *name = m.v[k];
            const char *sl = strrchr(name, '/');

            if (sl != NULL && sl[1] != '\0')
                name = sl + 1;
            else if (sl != NULL && sl != name) {
                const char *p = sl;

                while (p > m.v[k] && p[-1] != '/')
                    p--;
                name = p;
            }
            str_fmt(&e->o, "%-*s", (int) w, name);
            if (++col == percol) {
                str_addc(&e->o, '\n');
                col = 0;
            }
        }
        if (col)
            str_addc(&e->o, '\n');
        out_prompt_text(e, full_prompt);
        ed_flush(e);
        refresh(e);
        e->last_tab = 0;
        goto out;
    } else {
        str_addc(&e->o, '\a');
        ed_flush(e);
    }
    e->last_tab = 1;
    strv_free(&m);
    free(word);
    return;
out:
    strv_free(&m);
    free(word);
}

/* ------------------------------------------------------------------ reading a line */

static char *read_plain(const char *prompt)
{
    struct str s;
    char c;

    if (prompt[0]) {
        for (const char *p = prompt; *p; p++)
            if (*p != '\001' && *p != '\002')
                outc(&out2, *p);
        outflush(&out2);
    }
    str_init(&s);
    for (;;) {
        ssize_t n = read(0, &c, 1);

        if (n < 0 && errno == EINTR) {
            if (sigint_pending) {
                sigint_pending = 0;
                lineedit_interrupted = 1;
                str_free(&s);
                return xstrdup("");
            }
            continue;
        }
        if (n <= 0)
            break;
        str_addc(&s, c);
        if (c == '\n')
            break;
    }
    if (s.len == 0) {
        str_free(&s);
        return NULL;
    }
    str_cstr(&s);
    return str_release(&s);
}

static int is_word_char(char c)
{
    return c != ' ' && c != '\t' && c != '/' && c != ';' && c != '|' && c != '&';
}

char *lineedit_read(const char *prompt)
{
    struct termios orig, raw;
    struct ed e;
    const char *last;
    int hidx = nhist;
    char *saved = NULL, *result = NULL;

    lineedit_interrupted = 0;
    flushall();
    if (!isatty(0) || tcgetattr(0, &orig) < 0)
        return read_plain(prompt);
    raw = orig;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~(ICRNL | INLCR | IXON);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(0, TCSADRAIN, &raw) < 0)
        return read_plain(prompt);

    memset(&e, 0, sizeof(e));
    str_init(&e.o);
    e.cols = term_cols();
    last = strrchr(prompt, '\n');
    e.prompt = last ? last + 1 : prompt;
    e.plen = prompt_visible_len(e.prompt);
    out_prompt_text(&e, prompt);
    ed_flush(&e);
    ed_grow(&e, 0);

    for (;;) {
        int k = read_key();
        int was_tab = e.last_tab;

        e.last_tab = 0;
        if (e.uneed > 0 && !(k >= 0x80 && k < 0xC0))
            e.uneed = 0;        /* a UTF-8 character cut short is dropped */
        if (k < 0) {
            /* read error / EOF on the terminal */
            if (e.len == 0)
                break;
            k = '\r';
        }
        if (k == '\r' || k == '\n') {
            str_addc(&e.o, '\n');
            ed_flush(&e);
            e.b[e.len] = '\0';
            result = xmalloc(e.len + 2);
            memcpy(result, e.b, e.len);
            result[e.len] = '\n';
            result[e.len + 1] = '\0';
            break;
        }
        switch (k) {
        case 3:     /* Ctrl+C */
            str_adds(&e.o, "^C\n");
            ed_flush(&e);
            sigint_pending = 0;
            lineedit_interrupted = 1;
            result = xstrdup("");
            goto done;
        case 4:     /* Ctrl+D */
            if (e.len == 0) {
                if (opt.ignoreeof) {
                    str_adds(&e.o, "\r\nUse \"exit\" to leave the shell.\n");
                    out_prompt_text(&e, prompt);
                    ed_flush(&e);
                    break;
                }
                str_addc(&e.o, '\n');
                ed_flush(&e);
                goto done;
            }
            ed_delete(&e, e.pos, char_next(&e, e.pos), 0);
            break;
        case 127:
        case 8:     /* Backspace */
            if (e.pos > 0)
                ed_delete(&e, char_prev(&e, e.pos), e.pos, 0);
            break;
        case K_DEL:
            if (e.pos < e.len)
                ed_delete(&e, e.pos, char_next(&e, e.pos), 0);
            break;
        case 1:     /* Ctrl+A */
        case K_HOME:
            e.pos = 0;
            refresh(&e);
            break;
        case 5:     /* Ctrl+E */
        case K_END:
            e.pos = e.len;
            refresh(&e);
            break;
        case 2:     /* Ctrl+B */
        case K_LEFT:
            if (e.pos > 0) {
                e.pos = char_prev(&e, e.pos);
                refresh(&e);
            }
            break;
        case 6:     /* Ctrl+F */
        case K_RIGHT:
            if (e.pos < e.len) {
                e.pos = char_next(&e, e.pos);
                refresh(&e);
            }
            break;
        case K_WLEFT:
            while (e.pos > 0 && !is_word_char(e.b[e.pos - 1]))
                e.pos--;
            while (e.pos > 0 && is_word_char(e.b[e.pos - 1]))
                e.pos--;
            refresh(&e);
            break;
        case K_WRIGHT:
            while (e.pos < e.len && !is_word_char(e.b[e.pos]))
                e.pos++;
            while (e.pos < e.len && is_word_char(e.b[e.pos]))
                e.pos++;
            refresh(&e);
            break;
        case 11:    /* Ctrl+K */
            ed_delete(&e, e.pos, e.len, 1);
            break;
        case 21:    /* Ctrl+U */
            ed_delete(&e, 0, e.pos, 1);
            break;
        case 23:    /* Ctrl+W */
        case K_WBDEL: {
            size_t p = e.pos;

            while (p > 0 && (e.b[p - 1] == ' ' || e.b[p - 1] == '\t'))
                p--;
            while (p > 0 && e.b[p - 1] != ' ' && e.b[p - 1] != '\t')
                p--;
            ed_delete(&e, p, e.pos, 1);
            break;
        }
        case K_WDEL: {
            size_t p = e.pos;

            while (p < e.len && !is_word_char(e.b[p]))
                p++;
            while (p < e.len && is_word_char(e.b[p]))
                p++;
            ed_delete(&e, e.pos, p, 1);
            break;
        }
        case 25:    /* Ctrl+Y */
            if (e.kill != NULL)
                ed_insert(&e, e.kill, strlen(e.kill));
            break;
        case 20:    /* Ctrl+T */
            /* Swaps the characters before and under the cursor (the last two at the end) */
            if (e.pos > 0 && e.len > 1) {
                size_t p = e.pos == e.len ? char_prev(&e, e.pos) : e.pos;
                size_t q = char_prev(&e, p), r = char_next(&e, p);
                char t[8];

                if (p > 0 && p - q <= sizeof(t)) {
                    memcpy(t, e.b + q, p - q);
                    memmove(e.b + q, e.b + p, r - p);
                    memcpy(e.b + q + (r - p), t, p - q);
                    e.pos = r;
                    refresh(&e);
                }
            }
            break;
        case 12:    /* Ctrl+L */
            str_adds(&e.o, "\033[H\033[2J");
            out_prompt_text(&e, prompt);
            ed_flush(&e);
            refresh(&e);
            break;
        case 16:    /* Ctrl+P */
        case K_UP:
            if (hidx > 0) {
                if (hidx == nhist) {
                    e.b[e.len] = '\0';
                    free(saved);
                    saved = xstrdup(e.b);
                }
                hidx--;
                ed_set(&e, hist[hidx]);
            }
            break;
        case 14:    /* Ctrl+N */
        case K_DOWN:
            if (hidx < nhist) {
                hidx++;
                ed_set(&e, hidx == nhist ? (saved ? saved : "") : hist[hidx]);
            }
            break;
        case '\t':
            e.last_tab = was_tab;
            complete(&e, prompt);
            break;
        default:
            if (k >= 32 && k < 256 && k != 127) {
                char c = (char) k;

                if (e.uneed > 0 && is_cont(c)) {
                    e.u[e.ulen++] = c;
                    if (--e.uneed == 0)
                        ed_insert(&e, e.u, (size_t) e.ulen);
                } else if (k >= 0xC2 && k <= 0xF4) {
                    e.u[0] = c;
                    e.ulen = 1;
                    e.uneed = k < 0xE0 ? 1 : k < 0xF0 ? 2 : 3;
                } else {
                    ed_insert(&e, &c, 1);
                }
            }
            break;
        }
    }
done:
    tcsetattr(0, TCSADRAIN, &orig);
    free(saved);
    free(e.kill);
    free(e.b);
    str_free(&e.o);
    return result;
}
