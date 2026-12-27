/*
 * more - page through text one screenful at a time.
 *
 * Keys are read from /dev/tty in raw mode, so data may come from a pipe.
 * Lines read so far are kept in memory, which allows paging backwards
 * even on pipes. The screen size comes from TIOCGWINSZ (or LINES/COLUMNS,
 * default 25x80). When standard output is not a terminal more behaves
 * like cat.
 *
 * Keys: space/f next page, enter/j next line, d half page, b/k back,
 * g/G first/last page, /re search, n next match, = line number,
 * :n/:p next/previous file, h help, q quit.
 */
#include <errno.h>
#include <fcntl.h>
#include <regex.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

struct doc {
    const char *name;
    FILE *fp;
    char **lines;
    size_t nlines, cap;
    int eof;
    long long size, readbytes;
};

static int rows = 25, cols = 80;
static int ttyfd = -1;
static struct termios saved;
static int raw_on;
static regex_t lastre;
static int have_re;

static void restore_tty(void)
{
    if (raw_on) {
        tcsetattr(ttyfd, TCSAFLUSH, &saved);
        raw_on = 0;
    }
}

static void on_signal(int sig)
{
    restore_tty();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void set_raw(void)
{
    struct termios t = saved;

    t.c_lflag &= (tcflag_t) ~(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(ttyfd, TCSAFLUSH, &t) == 0)
        raw_on = 1;
}

static void cat_stream(FILE *f)
{
    char buf[4096];
    size_t n;

    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        fwrite(buf, 1, n, stdout);
}

/* Reads one more line; returns 0 at the end of the file */
static int load_line(struct doc *d)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    if (d->eof)
        return 0;
    n = getline(&line, &cap, d->fp);
    if (n < 0) {
        free(line);
        d->eof = 1;
        return 0;
    }
    d->readbytes += n;
    if (n > 0 && line[n - 1] == '\n')
        line[n - 1] = '\0';
    if (d->nlines == d->cap) {
        d->cap = d->cap ? d->cap * 2 : 256;
        d->lines = realloc(d->lines, d->cap * sizeof(*d->lines));
        if (d->lines == NULL) {
            restore_tty();
            fprintf(stderr, "more: out of memory\n");
            exit(1);
        }
    }
    d->lines[d->nlines++] = line;
    return 1;
}

static int have_line(struct doc *d, size_t i)
{
    while (i >= d->nlines)
        if (!load_line(d))
            return 0;
    return 1;
}

/* Screen rows taken by a line */
static int line_rows(const char *s)
{
    int col = 0, r = 1;

    for (; *s; s++) {
        int w = *s == '\t' ? 8 - col % 8 : 1;

        if (col + w > cols) {
            r++;
            col = 0;
        }
        col += w;
    }
    return r;
}

static void put_line(const char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char) *s;

        if (c < 32 && c != '\t' && c != '\033') {
            putchar('^');
            putchar(c + '@');
        } else {
            putchar(c);
        }
    }
    putchar('\n');
}

/* Prints lines from *pos until about n screen rows are filled */
static void show(struct doc *d, size_t *pos, int n)
{
    while (n > 0 && have_line(d, *pos)) {
        put_line(d->lines[*pos]);
        n -= line_rows(d->lines[*pos]);
        (*pos)++;
    }
}

static int read_key(void)
{
    unsigned char c;

    fflush(stdout);
    if (read(ttyfd, &c, 1) != 1)
        return 'q';
    return c;
}

static void prompt(struct doc *d, const char *extra)
{
    printf("\033[7m--More--");
    if (extra != NULL)
        printf("%s", extra);
    else if (d->size > 0)
        printf("(%d%%)", (int) (d->readbytes * 100 / d->size));
    printf("\033[0m");
    fflush(stdout);
}

static void clear_prompt(void)
{
    printf("\r\033[K");
}

/* Reads a line from the tty with echo (for / and :) */
static int read_text(const char *lead, char *buf, size_t size)
{
    size_t n = 0;

    clear_prompt();
    printf("%s", lead);
    for (;;) {
        int c = read_key();

        if (c == '\r' || c == '\n')
            break;
        if (c == 27 || c == 3) {
            clear_prompt();
            return 0;
        }
        if (c == 127 || c == 8) {
            if (n > 0) {
                n--;
                printf("\b \b");
            } else {
                clear_prompt();
                return 0;
            }
            continue;
        }
        if (n + 1 < size && c >= 32) {
            buf[n++] = (char) c;
            putchar(c);
        }
    }
    buf[n] = '\0';
    clear_prompt();
    return 1;
}

static void redraw(struct doc *d, size_t top, size_t *bottom)
{
    printf("\033[H\033[2J");
    *bottom = top;
    show(d, bottom, rows - 1);
}

static long search(struct doc *d, size_t from)
{
    for (size_t i = from; have_line(d, i); i++)
        if (regexec(&lastre, d->lines[i], 0, NULL, 0) == 0)
            return (long) i;
    return -1;
}

/* Pages one document; returns 'n' next file, 'p' previous, 'q' quit */
static int page(struct doc *d, int nfiles)
{
    size_t top = 0, bottom = 0;
    char buf[256];

    if (nfiles > 1)
        printf("::::::::::::::\n%s\n::::::::::::::\n", d->name);
    show(d, &bottom, rows - (nfiles > 1 ? 4 : 1));
    for (;;) {
        int c;

        if (!have_line(d, bottom) && d->eof)
            return 'n';
        prompt(d, NULL);
        c = read_key();
        clear_prompt();
        switch (c) {
        case 'q': case 'Q':
            return 'q';
        case ' ': case 'f': case 'z': case 6:
            top = bottom;
            show(d, &bottom, rows - 1);
            break;
        case '\r': case '\n': case 'j': case 'e':
            top++;
            show(d, &bottom, 1);
            break;
        case 'd': case 4:
            top += (size_t) (rows / 2);
            show(d, &bottom, rows / 2);
            break;
        case 'b': case 2:
            top = top > (size_t) (rows - 1) ? top - (size_t) (rows - 1) : 0;
            redraw(d, top, &bottom);
            break;
        case 'k': case 'y':
            top = top > 0 ? top - 1 : 0;
            redraw(d, top, &bottom);
            break;
        case 'g': case '<':
            top = 0;
            redraw(d, top, &bottom);
            break;
        case 'G': case '>':
            while (load_line(d))
                ;
            top = d->nlines > (size_t) (rows - 1) ? d->nlines - (size_t) (rows - 1) : 0;
            redraw(d, top, &bottom);
            break;
        case '=':
            snprintf(buf, sizeof(buf), "(line %zu)", bottom);
            prompt(d, buf);
            read_key();
            clear_prompt();
            break;
        case '/': case 'n': {
            long at;

            if (c == '/') {
                if (!read_text("/", buf, sizeof(buf)) || buf[0] == '\0') {
                    if (!have_re)
                        break;
                } else {
                    if (have_re)
                        regfree(&lastre);
                    have_re = regcomp(&lastre, buf, REG_NOSUB) == 0;
                    if (!have_re) {
                        prompt(d, "(bad pattern)");
                        read_key();
                        clear_prompt();
                        break;
                    }
                }
            }
            if (!have_re)
                break;
            at = search(d, top + 1);
            if (at < 0) {
                prompt(d, "(pattern not found)");
                read_key();
                clear_prompt();
                break;
            }
            top = (size_t) at;
            redraw(d, top, &bottom);
            break;
        }
        case ':':
            c = read_key();
            if (c == 'n' || c == 'p' || c == 'q')
                return c;
            break;
        case 'h': case '?':
            printf("space next page   enter next line   d half page   b back   g/G top/bottom\n"
                   "/re search   n next match   = line number   :n/:p next/prev file   q quit\n");
            break;
        default:
            break;
        }
    }
}

int main(int argc, char **argv)
{
    struct winsize ws;
    struct doc *docs;
    char *stdin_name[] = { "-", NULL };
    char **files;
    int nfiles, status = 0, opt;

    while ((opt = getopt(argc, argv, "dlsu")) != -1)
        if (opt == '?')
            return 1;
    files = argv + optind;
    nfiles = argc - optind;
    if (nfiles == 0) {
        files = stdin_name;
        nfiles = 1;
    }
    if (!isatty(1)) {
        for (int i = 0; i < nfiles; i++) {
            FILE *f = strcmp(files[i], "-") == 0 ? stdin : fopen(files[i], "r");

            if (f == NULL) {
                fprintf(stderr, "more: %s: %s\n", files[i], strerror(errno));
                status = 1;
                continue;
            }
            if (nfiles > 1)
                printf("::::::::::::::\n%s\n::::::::::::::\n", files[i]);
            cat_stream(f);
            if (f != stdin)
                fclose(f);
        }
        return fflush(stdout) != 0 || status;
    }

    ttyfd = open("/dev/tty", O_RDWR);
    if (ttyfd < 0 || tcgetattr(ttyfd, &saved) != 0) {
        fprintf(stderr, "more: can't open /dev/tty: %s\n", strerror(errno));
        return 1;
    }
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 1 && ws.ws_col > 0) {
        rows = ws.ws_row;
        cols = ws.ws_col;
    } else {
        if (getenv("LINES") && atoi(getenv("LINES")) > 1)
            rows = atoi(getenv("LINES"));
        if (getenv("COLUMNS") && atoi(getenv("COLUMNS")) > 0)
            cols = atoi(getenv("COLUMNS"));
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGQUIT, on_signal);
    set_raw();

    docs = calloc((size_t) nfiles, sizeof(*docs));
    if (docs == NULL)
        return 1;
    for (int i = 0; i < nfiles;) {
        struct doc *d = &docs[i];
        int r;

        if (d->fp == NULL && !d->eof) {
            struct stat st;

            d->name = files[i];
            d->fp = strcmp(files[i], "-") == 0 ? stdin : fopen(files[i], "r");
            if (d->fp == NULL) {
                fprintf(stderr, "more: %s: %s\n", files[i], strerror(errno));
                status = 1;
                i++;
                continue;
            }
            if (fstat(fileno(d->fp), &st) == 0 && S_ISREG(st.st_mode))
                d->size = st.st_size;
        }
        r = page(d, nfiles);
        if (r == 'q')
            break;
        if (r == 'p')
            i = i > 0 ? i - 1 : 0;
        else
            i++;
    }
    fflush(stdout);
    restore_tty();
    return status;
}
