/*
 * ls [-1AaCcdFHhiLlnpRrSstu] [file...]: list directory contents.
 *
 * Output is one name per line unless stdout is a terminal (or -C), where
 * names go in columns sorted down. -l long format (mode, links, owner,
 * group, size, date, name), -n like -l with numeric ids, -a all entries,
 * -A all but . and .., -d directories as plain entries, -F/-p type
 * indicators, -R recursive, -h human sizes, -i inode numbers, -s sizes in
 * 1 KiB blocks, -t/-S sort by time/size, -c/-u use ctime/atime, -r reverse,
 * -L follows symbolic links, -H only those given as operands.
 */

#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

enum { FMT_ONE, FMT_COLUMNS, FMT_LONG };
enum { SORT_NAME, SORT_TIME, SORT_SIZE };
enum { ALL_NONE, ALL_ALMOST, ALL_ALL };

static int format, sort_by = SORT_NAME, reverse, show_all = ALL_NONE, dirs_as_files;
static int classify, slash_dirs, recursive, human, show_inode, show_blocks, numeric_ids;
static int follow_all, follow_args;
static char time_field = 'm';   /* m, c or a */
static int term_width = 80;
static int status;
static time_t now;

struct entry {
    char *name;     /* as displayed */
    char *path;     /* to stat/open */
    struct stat st;
    int ok;         /* st is valid */
};

static time_t entry_time(const struct entry *e)
{
    return time_field == 'c' ? e->st.st_ctime : time_field == 'a' ? e->st.st_atime : e->st.st_mtime;
}

static int cmp_entries(const void *pa, const void *pb)
{
    const struct entry *a = pa, *b = pb;
    int r = 0;

    if (sort_by == SORT_TIME) {
        time_t ta = entry_time(a), tb = entry_time(b);
        r = ta > tb ? -1 : ta < tb;
    } else if (sort_by == SORT_SIZE) {
        r = a->st.st_size > b->st.st_size ? -1 : a->st.st_size < b->st.st_size;
    }
    if (r == 0)
        r = strcmp(a->name, b->name);
    return reverse ? -r : r;
}

static void sort_entries(struct entry *v, size_t n)
{
    qsort(v, n, sizeof *v, cmp_entries);
}

static char indicator(const struct entry *e)
{
    mode_t m = e->st.st_mode;

    if (!e->ok)
        return 0;
    if (S_ISDIR(m))
        return classify || slash_dirs ? '/' : 0;
    if (!classify)
        return 0;
    if (S_ISLNK(m))
        return '@';
    if (S_ISFIFO(m))
        return '|';
    if (S_ISSOCK(m))
        return '=';
    if (S_ISREG(m) && (m & (S_IXUSR | S_IXGRP | S_IXOTH)))
        return '*';
    return 0;
}

static long long kblocks(const struct entry *e)
{
    return ((long long) e->st.st_blocks + 1) / 2;
}

static void blocks_text(const struct entry *e, char *buf)
{
    if (human)
        cu_human((long long) e->st.st_blocks * 512, buf);
    else
        sprintf(buf, "%lld", kblocks(e));
}

static int num_width(unsigned long long v)
{
    int w = 1;

    while (v >= 10) {
        v /= 10;
        w++;
    }
    return w;
}

/* Inode and block prefixes, padded to the given widths */
static int print_prefix(const struct entry *e, int iw, int bw)
{
    int len = 0;

    if (show_inode)
        len += printf("%*lu ", iw, (unsigned long) e->st.st_ino);
    if (show_blocks) {
        char b[24];
        blocks_text(e, b);
        len += printf("%*s ", bw, b);
    }
    return len;
}

static int print_name(const struct entry *e)
{
    char ind = indicator(e);

    fputs(e->name, stdout);
    if (ind) {
        putchar(ind);
        return (int) strlen(e->name) + 1;
    }
    return (int) strlen(e->name);
}

static void prefix_widths(const struct entry *v, size_t n, int *iw, int *bw)
{
    *iw = *bw = 0;
    for (size_t i = 0; i < n; i++) {
        char b[24];
        int w;
        if (num_width(v[i].st.st_ino) > *iw)
            *iw = num_width(v[i].st.st_ino);
        blocks_text(&v[i], b);
        w = (int) strlen(b);
        if (w > *bw)
            *bw = w;
    }
}

static void size_text(const struct entry *e, char *buf)
{
    if (S_ISCHR(e->st.st_mode) || S_ISBLK(e->st.st_mode))
        sprintf(buf, "%u, %u", major(e->st.st_rdev), minor(e->st.st_rdev));
    else if (human)
        cu_human((long long) e->st.st_size, buf);
    else
        sprintf(buf, "%lld", (long long) e->st.st_size);
}

static void list_long(struct entry *v, size_t n)
{
    int lw = 0, uw = 0, gw = 0, sw = 0, iw, bw;
    char buf[64];

    prefix_widths(v, n, &iw, &bw);
    for (size_t i = 0; i < n; i++) {
        int w;
        if (!v[i].ok)
            continue;
        w = num_width(v[i].st.st_nlink);
        if (w > lw)
            lw = w;
        w = (int) strlen(numeric_ids ? (sprintf(buf, "%u", (unsigned) v[i].st.st_uid), buf)
                                     : cu_user_name(v[i].st.st_uid));
        if (w > uw)
            uw = w;
        w = (int) strlen(numeric_ids ? (sprintf(buf, "%u", (unsigned) v[i].st.st_gid), buf)
                                     : cu_group_name(v[i].st.st_gid));
        if (w > gw)
            gw = w;
        size_text(&v[i], buf);
        w = (int) strlen(buf);
        if (w > sw)
            sw = w;
    }

    for (size_t i = 0; i < n; i++) {
        struct entry *e = &v[i];
        char mode[11], date[32], size[32];
        struct tm tm;
        time_t t;

        if (!e->ok)
            continue;
        print_prefix(e, iw, bw);
        cu_mode_string(e->st.st_mode, mode);
        size_text(e, size);
        t = entry_time(e);
        gmtime_r(&t, &tm);
        /* Recent (last six months, not in the future): time; else year */
        if (t <= now + 60 && now - t < 182L * 24 * 3600)
            strftime(date, sizeof date, "%b %e %H:%M", &tm);
        else
            strftime(date, sizeof date, "%b %e  %Y", &tm);
        printf("%s %*lu ", mode, lw, (unsigned long) e->st.st_nlink);
        if (numeric_ids)
            printf("%-*u %-*u ", uw, (unsigned) e->st.st_uid, gw, (unsigned) e->st.st_gid);
        else {
            printf("%-*s ", uw, cu_user_name(e->st.st_uid));
            printf("%-*s ", gw, cu_group_name(e->st.st_gid));
        }
        printf("%*s %s ", sw, size, date);
        print_name(e);
        if (S_ISLNK(e->st.st_mode)) {
            char target[1024];
            ssize_t n = readlink(e->path, target, sizeof target - 1);
            if (n >= 0) {
                target[n] = '\0';
                printf(" -> %s", target);
            }
        }
        putchar('\n');
    }
}

static void list_one(struct entry *v, size_t n)
{
    int iw, bw;

    prefix_widths(v, n, &iw, &bw);
    for (size_t i = 0; i < n; i++) {
        print_prefix(&v[i], iw, bw);
        print_name(&v[i]);
        putchar('\n');
    }
}

static int entry_width(const struct entry *e, int iw, int bw)
{
    int w = (int) strlen(e->name) + (indicator(e) != 0);

    if (show_inode)
        w += iw + 1;
    if (show_blocks)
        w += bw + 1;
    return w;
}

/* Columns sorted down; each column as wide as its widest name (+2) and as
   many columns as fit the terminal width */
static void list_columns(struct entry *v, size_t n)
{
    int iw, bw, cols = 1, rows = (int) n, *w, *colw;

    if (n == 0)
        return;
    prefix_widths(v, n, &iw, &bw);
    w = cu_xmalloc(n * sizeof *w);
    colw = cu_xmalloc(n * sizeof *colw);
    for (size_t i = 0; i < n; i++)
        w[i] = entry_width(&v[i], iw, bw);
    for (int c = (int) n; c > 1; c--) {
        int r = ((int) n + c - 1) / c, total = 0;
        if ((r - 1) * c >= (int) n && c > 1)    /* same rows with fewer columns */
            continue;
        for (int k = 0; k < c; k++) {
            int m = 0;
            for (int j = k * r; j < (k + 1) * r && j < (int) n; j++)
                if (w[j] > m)
                    m = w[j];
            total += m + (k + 1 < c ? 2 : 0);
        }
        if (total <= term_width) {
            cols = c;
            rows = r;
            break;
        }
    }
    for (int k = 0; k < cols; k++) {
        colw[k] = 0;
        for (int j = k * rows; j < (k + 1) * rows && j < (int) n; j++)
            if (w[j] > colw[k])
                colw[k] = w[j];
    }
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            size_t i = (size_t) (c * rows + r);
            int len;
            if (i >= n)
                break;
            len = print_prefix(&v[i], iw, bw) + print_name(&v[i]);
            if (c + 1 < cols && i + (size_t) rows < n)
                printf("%*s", colw[c] + 2 - len, "");
        }
        putchar('\n');
    }
    free(w);
    free(colw);
}

static void list_entries(struct entry *v, size_t n)
{
    if (format == FMT_LONG)
        list_long(v, n);
    else if (format == FMT_COLUMNS)
        list_columns(v, n);
    else
        list_one(v, n);
}

static void free_entries(struct entry *v, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        free(v[i].name);
        free(v[i].path);
    }
    free(v);
}

static void list_dir(const char *path, int header, int *first);

static void list_dir_entries(const char *path)
{
    DIR *d = opendir(path);
    struct dirent *de;
    struct entry *v;
    size_t n = 0, cap = 32;

    if (d == NULL) {
        warn("%s", path);
        status = status ? status : 1;
        return;
    }
    v = cu_xmalloc(cap * sizeof *v);
    errno = 0;
    while ((de = readdir(d)) != NULL) {
        const char *nm = de->d_name;
        if (nm[0] == '.') {
            if (show_all == ALL_NONE)
                continue;
            if (show_all == ALL_ALMOST && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0')))
                continue;
        }
        if (n == cap) {
            cap *= 2;
            v = realloc(v, cap * sizeof *v);
            if (v == NULL)
                err(2, NULL);
        }
        v[n].name = cu_xstrdup(nm);
        v[n].path = cu_join(path, nm);
        v[n].ok = (follow_all ? stat(v[n].path, &v[n].st) == 0 || lstat(v[n].path, &v[n].st) == 0
                              : lstat(v[n].path, &v[n].st) == 0);
        if (!v[n].ok) {
            warn("%s", v[n].path);
            status = 1;
            memset(&v[n].st, 0, sizeof v[n].st);
        }
        n++;
    }
    closedir(d);
    sort_entries(v, n);

    if (format == FMT_LONG || show_blocks) {
        long long total = 0;
        char buf[24];
        for (size_t i = 0; i < n; i++)
            total += v[i].st.st_blocks;
        if (human)
            printf("total %s\n", cu_human(total * 512, buf));
        else
            printf("total %lld\n", (total + 1) / 2);
    }
    list_entries(v, n);

    if (recursive) {
        int first = 0;
        for (size_t i = 0; i < n; i++) {
            const char *nm = v[i].name;
            if (!v[i].ok || !S_ISDIR(v[i].st.st_mode))
                continue;
            if (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0)
                continue;
            list_dir(v[i].path, 1, &first);
        }
    }
    free_entries(v, n);
}

static void list_dir(const char *path, int header, int *first)
{
    if (!*first)
        putchar('\n');
    *first = 0;
    if (header)
        printf("%s:\n", path);
    list_dir_entries(path);
}

int main(int argc, char *argv[])
{
    struct entry *files, *dirs;
    size_t nfiles = 0, ndirs = 0;
    int c, first = 1, nops;
    struct winsize ws;
    const char *cols;

    format = isatty(STDOUT_FILENO) ? FMT_COLUMNS : FMT_ONE;
    while ((c = getopt(argc, argv, "1AaCcdFHhiLlnpRrSstu")) != -1) {
        switch (c) {
        case '1': format = FMT_ONE; break;
        case 'A': show_all = ALL_ALMOST; break;
        case 'a': show_all = ALL_ALL; break;
        case 'C': format = FMT_COLUMNS; break;
        case 'c': time_field = 'c'; break;
        case 'd': dirs_as_files = 1; break;
        case 'F': classify = 1; break;
        case 'H': follow_args = 1; break;
        case 'h': human = 1; break;
        case 'L': follow_all = 1; break;
        case 'i': show_inode = 1; break;
        case 'l': format = FMT_LONG; break;
        case 'n': format = FMT_LONG; numeric_ids = 1; break;
        case 'p': slash_dirs = 1; break;
        case 'R': recursive = 1; break;
        case 'r': reverse = 1; break;
        case 'S': sort_by = SORT_SIZE; break;
        case 's': show_blocks = 1; break;
        case 't': sort_by = SORT_TIME; break;
        case 'u': time_field = 'a'; break;
        default: cu_usage(2, "ls [-1AaCcdFHhiLlnpRrSstu] [file...]");
        }
    }
    if (dirs_as_files)
        recursive = 0;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        term_width = ws.ws_col;
    else if ((cols = getenv("COLUMNS")) != NULL && atoi(cols) > 0)
        term_width = atoi(cols);
    now = time(NULL);

    if (optind >= argc)
        argv[--optind] = ".";
    nops = argc - optind;
    files = cu_xmalloc((size_t) nops * sizeof *files);
    dirs = cu_xmalloc((size_t) nops * sizeof *dirs);
    for (int i = optind; i < argc; i++) {
        struct entry e = { .name = cu_xstrdup(argv[i]), .path = cu_xstrdup(argv[i]) };
        /* Operands that are links: followed unless -l, -d or -F (or -H/-L) */
        int follow = follow_all || follow_args || !(format == FMT_LONG || dirs_as_files || classify);
        if ((follow ? stat(argv[i], &e.st) : -1) < 0 && lstat(argv[i], &e.st) < 0) {
            warn("%s", argv[i]);
            status = 2;
            free(e.name);
            free(e.path);
            continue;
        }
        e.ok = 1;
        if (S_ISDIR(e.st.st_mode) && !dirs_as_files)
            dirs[ndirs++] = e;
        else
            files[nfiles++] = e;
    }

    sort_entries(files, nfiles);
    list_entries(files, nfiles);
    first = nfiles == 0;
    sort_entries(dirs, ndirs);
    for (size_t i = 0; i < ndirs; i++)
        list_dir(dirs[i].path, nops > 1 || recursive, &first);
    free_entries(files, nfiles);
    free_entries(dirs, ndirs);
    return cu_finish(status);
}
