/* <mntent.h>: tables of mounted filesystems */

#include <mntent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FILE *setmntent(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int endmntent(FILE *f)
{
    if (f)
        fclose(f);
    return 1;
}

/* Next field, with \040 and the like made characters again */
static char *field(char **line)
{
    char *start = *line + strspn(*line, " \t"), *from = start, *to = start;

    while (*from && *from != ' ' && *from != '\t') {
        if (from[0] == '\\' && from[1] >= '0' && from[1] <= '3' && from[2] >= '0' && from[2] <= '7' &&
            from[3] >= '0' && from[3] <= '7') {
            *to++ = (char) ((from[1] - '0') << 6 | (from[2] - '0') << 3 | (from[3] - '0'));
            from += 4;
        } else {
            *to++ = *from++;
        }
    }
    *line = *from ? from + 1 : from;
    *to = '\0';
    return start;
}

struct mntent *getmntent_r(FILE *restrict f, struct mntent *restrict m, char *restrict buf, int size)
{
    while (fgets(buf, size, f)) {
        char *p = buf;
        size_t len = strlen(buf);

        if (len && buf[len - 1] == '\n') {
            buf[len - 1] = '\0';
        } else {
            int c;

            while ((c = getc(f)) != EOF && c != '\n')
                ;
        }
        p += strspn(p, " \t");
        if (!*p || *p == '#')
            continue;
        m->mnt_fsname = field(&p);
        m->mnt_dir = field(&p);
        m->mnt_type = field(&p);
        m->mnt_opts = field(&p);
        m->mnt_freq = atoi(field(&p));
        m->mnt_passno = atoi(field(&p));
        return m;
    }
    return NULL;
}

struct mntent *getmntent(FILE *f)
{
    static struct mntent m;
    static char buf[4096];

    return getmntent_r(f, &m, buf, sizeof buf);
}

static void put_field(FILE *f, const char *s)
{
    for (; *s; s++)
        if (strchr(" \t\n\\", *s))
            fprintf(f, "\\%03o", (unsigned char) *s);
        else
            putc(*s, f);
    putc(' ', f);
}

int addmntent(FILE *restrict f, const struct mntent *restrict m)
{
    if (fseek(f, 0, SEEK_END))
        return 1;
    put_field(f, m->mnt_fsname);
    put_field(f, m->mnt_dir);
    put_field(f, m->mnt_type);
    put_field(f, m->mnt_opts);
    return fprintf(f, "%d %d\n", m->mnt_freq, m->mnt_passno) < 0;
}

char *hasmntopt(const struct mntent *m, const char *opt)
{
    size_t len = strlen(opt);

    for (char *p = m->mnt_opts; *p; p += strcspn(p, ","), p += *p == ',')
        if (!strncmp(p, opt, len) && (p[len] == '\0' || p[len] == ',' || p[len] == '='))
            return p;
    return NULL;
}
