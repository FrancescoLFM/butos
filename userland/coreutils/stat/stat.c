/*
 * stat [-L] [-t] [-c format] file...: file status.
 * Default output is a multi-line report; -c prints format for each file:
 * %n name, %N quoted name, %s size, %b blocks, %B block unit (512),
 * %o I/O block, %F type, %f raw mode (hex), %a octal permissions, %A
 * ls-style mode, %i inode, %h links, %u/%U uid/user, %g/%G gid/group,
 * %d/%D device (decimal/hex), %t/%T rdev major/minor (hex), %x/%X atime
 * (text/epoch), %y/%Y mtime, %z/%Z ctime, %w/%W birth ("-"/0), %% a %.
 * -t is the terse form. -L follows links (the default doesn't).
 */

#include <err.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "stat [-Lt] [-c format] file..."

static const char *type_name(mode_t m)
{
    switch (m & S_IFMT) {
    case S_IFREG: return "regular file";
    case S_IFDIR: return "directory";
    case S_IFCHR: return "character special file";
    case S_IFBLK: return "block special file";
    case S_IFIFO: return "fifo";
    case S_IFLNK: return "symbolic link";
    case S_IFSOCK: return "socket";
    }
    return "unknown";
}

static void time_text(time_t t, char *buf, size_t size)
{
    struct tm tm;

    gmtime_r(&t, &tm);
    strftime(buf, size, "%Y-%m-%d %H:%M:%S.000000000 +0000", &tm);
}

static void format_one(const char *fmt, const char *name, const struct stat *st)
{
    char buf[64];

    for (const char *p = fmt; *p; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': putchar('\n'); break;
            case 't': putchar('\t'); break;
            case '\\': putchar('\\'); break;
            default: putchar('\\'); putchar(*p); break;
            }
            continue;
        }
        if (*p != '%' || p[1] == '\0') {
            putchar(*p);
            continue;
        }
        switch (*++p) {
        case '%': putchar('%'); break;
        case 'n': fputs(name, stdout); break;
        case 'N': printf("'%s'", name); break;
        case 's': printf("%lld", (long long) st->st_size); break;
        case 'b': printf("%ld", (long) st->st_blocks); break;
        case 'B': fputs("512", stdout); break;
        case 'o': printf("%ld", (long) st->st_blksize); break;
        case 'F': fputs(type_name(st->st_mode), stdout); break;
        case 'f': printf("%x", (unsigned) st->st_mode); break;
        case 'a': printf("%o", (unsigned) (st->st_mode & 07777)); break;
        case 'A': cu_mode_string(st->st_mode, buf); fputs(buf, stdout); break;
        case 'i': printf("%lu", (unsigned long) st->st_ino); break;
        case 'h': printf("%lu", (unsigned long) st->st_nlink); break;
        case 'u': printf("%u", (unsigned) st->st_uid); break;
        case 'U': fputs(cu_user_name(st->st_uid), stdout); break;
        case 'g': printf("%u", (unsigned) st->st_gid); break;
        case 'G': fputs(cu_group_name(st->st_gid), stdout); break;
        case 'd': printf("%u", (unsigned) st->st_dev); break;
        case 'D': printf("%x", (unsigned) st->st_dev); break;
        case 't': printf("%x", major(st->st_rdev)); break;
        case 'T': printf("%x", minor(st->st_rdev)); break;
        case 'x': time_text(st->st_atime, buf, sizeof buf); fputs(buf, stdout); break;
        case 'X': printf("%ld", (long) st->st_atime); break;
        case 'y': time_text(st->st_mtime, buf, sizeof buf); fputs(buf, stdout); break;
        case 'Y': printf("%ld", (long) st->st_mtime); break;
        case 'z': time_text(st->st_ctime, buf, sizeof buf); fputs(buf, stdout); break;
        case 'Z': printf("%ld", (long) st->st_ctime); break;
        case 'w': putchar('-'); break;
        case 'W': putchar('0'); break;
        default: putchar('%'); putchar(*p); break;
        }
    }
    putchar('\n');
}

static void report(const char *name, const struct stat *st)
{
    char mode[11], a[64], m[64], c[64];

    cu_mode_string(st->st_mode, mode);
    time_text(st->st_atime, a, sizeof a);
    time_text(st->st_mtime, m, sizeof m);
    time_text(st->st_ctime, c, sizeof c);
    printf("  File: %s\n", name);
    printf("  Size: %-15lld Blocks: %-10ld IO Block: %-6ld %s\n", (long long) st->st_size,
           (long) st->st_blocks, (long) st->st_blksize, type_name(st->st_mode));
    printf("Device: %xh/%ud\tInode: %-11lu Links: %lu", (unsigned) st->st_dev, (unsigned) st->st_dev,
           (unsigned long) st->st_ino, (unsigned long) st->st_nlink);
    if (S_ISCHR(st->st_mode) || S_ISBLK(st->st_mode))
        printf("     Device type: %x,%x", major(st->st_rdev), minor(st->st_rdev));
    putchar('\n');
    printf("Access: (%04o/%s)  Uid: (%5u/%8s)   ", (unsigned) (st->st_mode & 07777), mode,
           (unsigned) st->st_uid, cu_user_name(st->st_uid));
    printf("Gid: (%5u/%8s)\n", (unsigned) st->st_gid, cu_group_name(st->st_gid));
    printf("Access: %s\nModify: %s\nChange: %s\n Birth: -\n", a, m, c);
}

int main(int argc, char *argv[])
{
    const char *fmt = NULL;
    int c, follow = 0, status = 0;

    while ((c = getopt(argc, argv, "c:Lt")) != -1) {
        switch (c) {
        case 'c': fmt = optarg; break;
        case 'L': follow = 1; break;
        case 't': fmt = "%n %s %b %f %u %g %D %i %h %t %T %X %Y %Z %W %o"; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (optind >= argc) {
        warnx("missing operand");
        cu_usage(1, USAGE);
    }
    for (int i = optind; i < argc; i++) {
        struct stat st;
        int r = strcmp(argv[i], "-") == 0 ? fstat(STDIN_FILENO, &st)
                : follow ? stat(argv[i], &st) : lstat(argv[i], &st);
        if (r < 0) {
            warn("%s", argv[i]);
            status = 1;
            continue;
        }
        if (fmt)
            format_one(fmt, argv[i], &st);
        else
            report(argv[i], &st);
    }
    return cu_finish(status);
}
