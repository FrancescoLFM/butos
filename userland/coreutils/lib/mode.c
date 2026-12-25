/* File modes: ls-style strings and chmod-style (octal or symbolic) specs */

#include <sys/stat.h>
#include "cu.h"

void cu_mode_string(mode_t m, char buf[11])
{
    char t;

    switch (m & S_IFMT) {
    case S_IFDIR:  t = 'd'; break;
    case S_IFCHR:  t = 'c'; break;
    case S_IFBLK:  t = 'b'; break;
    case S_IFIFO:  t = 'p'; break;
    case S_IFLNK:  t = 'l'; break;
    case S_IFSOCK: t = 's'; break;
    default:       t = '-'; break;
    }
    buf[0] = t;
    buf[1] = m & S_IRUSR ? 'r' : '-';
    buf[2] = m & S_IWUSR ? 'w' : '-';
    buf[3] = m & S_ISUID ? (m & S_IXUSR ? 's' : 'S') : (m & S_IXUSR ? 'x' : '-');
    buf[4] = m & S_IRGRP ? 'r' : '-';
    buf[5] = m & S_IWGRP ? 'w' : '-';
    buf[6] = m & S_ISGID ? (m & S_IXGRP ? 's' : 'S') : (m & S_IXGRP ? 'x' : '-');
    buf[7] = m & S_IROTH ? 'r' : '-';
    buf[8] = m & S_IWOTH ? 'w' : '-';
    buf[9] = m & S_ISVTX ? (m & S_IXOTH ? 't' : 'T') : (m & S_IXOTH ? 'x' : '-');
    buf[10] = '\0';
}

#define ALLBITS (S_ISUID | S_ISGID | S_ISVTX | S_IRWXU | S_IRWXG | S_IRWXO)

/* Spreads the rwx bits of one class (shifted down to 0..7) to all classes */
static mode_t spread(mode_t rwx)
{
    return (rwx << 6) | (rwx << 3) | rwx;
}

int cu_parse_mode(const char *spec, mode_t old, int is_dir, mode_t *out)
{
    mode_t mode = old & ALLBITS, mask;
    const char *p = spec;

    if (*p >= '0' && *p <= '7') {
        mode_t v = 0;
        for (; *p; p++) {
            if (*p < '0' || *p > '7')
                return -1;
            v = v * 8 + (mode_t) (*p - '0');
            if (v > 07777)
                return -1;
        }
        *out = (old & ~ALLBITS) | v;
        return 0;
    }

    mask = umask(0);
    umask(mask);

    for (;;) {
        mode_t who = 0;
        int no_who;

        for (;; p++) {
            if (*p == 'u')
                who |= S_ISUID | S_IRWXU;
            else if (*p == 'g')
                who |= S_ISGID | S_IRWXG;
            else if (*p == 'o')
                who |= S_IRWXO;
            else if (*p == 'a')
                who |= ALLBITS;
            else
                break;
        }
        no_who = who == 0;
        if (no_who)
            who = ALLBITS;
        if (*p != '+' && *p != '-' && *p != '=')
            return -1;

        while (*p == '+' || *p == '-' || *p == '=') {
            char op = *p++;
            mode_t perm = 0;

            if (*p == 'u' || *p == 'g' || *p == 'o') {
                if (*p == 'u')
                    perm = spread((mode & S_IRWXU) >> 6);
                else if (*p == 'g')
                    perm = spread((mode & S_IRWXG) >> 3);
                else
                    perm = spread(mode & S_IRWXO);
                p++;
            } else {
                for (;; p++) {
                    if (*p == 'r')
                        perm |= S_IRUSR | S_IRGRP | S_IROTH;
                    else if (*p == 'w')
                        perm |= S_IWUSR | S_IWGRP | S_IWOTH;
                    else if (*p == 'x')
                        perm |= S_IXUSR | S_IXGRP | S_IXOTH;
                    else if (*p == 'X') {
                        if (is_dir || (mode & (S_IXUSR | S_IXGRP | S_IXOTH)))
                            perm |= S_IXUSR | S_IXGRP | S_IXOTH;
                    } else if (*p == 's')
                        perm |= S_ISUID | S_ISGID;
                    else if (*p == 't')
                        perm |= S_ISVTX;
                    else
                        break;
                }
            }
            perm &= who;
            if (no_who)
                perm &= ~mask;
            if (op == '+')
                mode |= perm;
            else if (op == '-')
                mode &= ~perm;
            else {
                mode_t clear = who;
                /* "=" keeps the set-id bits of directories unless named */
                if (is_dir)
                    clear &= ~(S_ISUID | S_ISGID);
                mode = (mode & ~clear) | perm;
            }
        }
        if (*p == '\0')
            break;
        if (*p != ',')
            return -1;
        p++;
    }
    *out = (old & ~ALLBITS) | mode;
    return 0;
}
