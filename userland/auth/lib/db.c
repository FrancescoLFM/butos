/* Changing /etc/passwd, /etc/group and /etc/shadow */

#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <shadow.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

/* The libc skips longer lines */
#define LINE_LEN_MAX    500

struct db db_passwd = { "/etc/passwd", 0644, NULL, 0, 0 };
struct db db_group = { "/etc/group", 0644, NULL, 0, 0 };
struct db db_shadow = { "/etc/shadow", 0600, NULL, 0, 0 };

static struct db *const all[] = { &db_passwd, &db_group, &db_shadow };

static void unlock(void)
{
    ulckpwdf();
}

static void *grow(void *p, size_t n)
{
    p = realloc(p, n);
    if (!p)
        err(1, NULL);
    return p;
}

static char *copy(const char *s)
{
    char *r = strdup(s);

    if (!r)
        err(1, NULL);
    return r;
}

static void append(struct db *db, char *line)
{
    db->lines = grow(db->lines, (size_t) (db->count + 1) * sizeof *db->lines);
    db->lines[db->count++] = line;
}

static void load(struct db *db)
{
    FILE *f = fopen(db->path, "re");
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    if (!f) {
        if (errno == ENOENT)
            return;
        err(1, "%s", db->path);
    }
    while ((n = getline(&line, &cap, f)) >= 0) {
        if (n > 0 && line[n - 1] == '\n')
            line[n - 1] = 0;
        append(db, copy(line));
    }
    if (ferror(f))
        err(1, "%s", db->path);
    fclose(f);
    free(line);
}

void db_open(void)
{
    size_t i;

    if (geteuid() != 0)
        errx(1, "only root can do that");
    umask(022);
    /* An interruption between two files would leave them different: no signals from the
       keyboard, and none (SIGKILL, SIGSTOP) from the user who runs passwd */
    auth_block_signals();
    if (setuid(0) < 0)
        err(1, "setuid");
    if (lckpwdf() < 0)
        err(1, "can't lock the user database");
    atexit(unlock);
    for (i = 0; i < 3; i++)
        load(all[i]);
}

static void save(struct db *db)
{
    char tmp[64];
    FILE *f;
    int fd, i;

    snprintf(tmp, sizeof tmp, "%s.new", db->path);
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 || !(f = fdopen(fd, "w")))
        err(1, "%s", tmp);
    for (i = 0; i < db->count; i++)
        if (db->lines[i])
            fprintf(f, "%s\n", db->lines[i]);
    if (fflush(f) == EOF || ferror(f) || fchmod(fd, db->mode) < 0 || fsync(fd) < 0 || fclose(f) == EOF ||
        rename(tmp, db->path) < 0) {
        int e = errno;

        unlink(tmp);
        errno = e;
        err(1, "%s was not changed", db->path);
    }
    db->changed = 0;
}

void db_close(void)
{
    size_t i;

    for (i = 0; i < 3; i++)
        if (all[i]->changed)
            save(all[i]);
}

int db_find(struct db *db, const char *name)
{
    size_t l = strlen(name);
    int i;

    for (i = 0; i < db->count; i++)
        if (db->lines[i] && !strncmp(db->lines[i], name, l) && db->lines[i][l] == ':')
            return i;
    return -1;
}

/* Start of field n, NULL if the line is shorter */
static char *field(char *line, int n)
{
    while (n-- > 0) {
        line = strchr(line, ':');
        if (!line)
            return NULL;
        line++;
    }
    return line;
}

char *db_get(struct db *db, int line, int n)
{
    char *f = field(db->lines[line], n), *r;

    r = copy(f ? f : "");
    r[strcspn(r, ":")] = 0;
    return r;
}

void db_set(struct db *db, int line, int n, const char *value)
{
    char *old = db->lines[line], *f, *new;
    size_t head, size;

    while (!(f = field(old, n))) {
        old = grow(old, strlen(old) + 2);
        strcat(old, ":");
    }
    head = (size_t) (f - old);
    f += strcspn(f, ":");
    size = head + strlen(value) + strlen(f) + 1;
    if (size > (db == &db_group ? 2 * LINE_LEN_MAX : LINE_LEN_MAX))
        errx(1, "%s: line too long", db->path);
    new = grow(NULL, size);
    snprintf(new, size, "%.*s%s%s", (int) head, old, value, f);
    free(old);
    db->lines[line] = new;
    db->changed = 1;
}

void db_add(struct db *db, const char *line)
{
    if (strlen(line) > LINE_LEN_MAX)
        errx(1, "%s: line too long", db->path);
    append(db, copy(line));
    db->changed = 1;
}

void db_delete(struct db *db, int line)
{
    free(db->lines[line]);
    db->lines[line] = NULL;
    db->changed = 1;
}

int db_member(int line, const char *user, int add)
{
    char *old = db_get(&db_group, line, 3), *new = grow(NULL, strlen(old) + strlen(user) + 2), *m, *next;
    int was = 0;

    *new = 0;
    for (m = strtok_r(old, ",", &next); m; m = strtok_r(NULL, ",", &next)) {
        if (!strcmp(m, user)) {
            was = 1;
            if (!add)
                continue;
        }
        strcat(strcat(new, *new ? "," : ""), m);
    }
    if (add && !was)
        strcat(strcat(new, *new ? "," : ""), user);
    if (was != add)
        db_set(&db_group, line, 3, new);
    free(old);
    free(new);
    return was != add;
}

void db_set_password(const char *name, const char *hash)
{
    int line = db_find(&db_shadow, name), user = db_find(&db_passwd, name);
    char buf[LINE_LEN_MAX], day[16];

    snprintf(day, sizeof day, "%ld", (long) (time(NULL) / 86400));
    if (line < 0) {
        snprintf(buf, sizeof buf, "%s:%s:%s:0:99999:7:::", name, hash, day);
        db_add(&db_shadow, buf);
    } else {
        db_set(&db_shadow, line, 1, hash);
        db_set(&db_shadow, line, 2, day);
    }
    if (user >= 0)
        db_set(&db_passwd, user, 1, "x");
}

int auth_valid_name(const char *s)
{
    size_t i, l = strlen(s);

    if (l == 0 || l > NAME_LEN_MAX || !(islower((unsigned char) *s) || *s == '_'))
        return 0;
    for (i = 1; i < l; i++)
        if (!islower((unsigned char) s[i]) && !isdigit((unsigned char) s[i]) && !strchr("_-.", s[i]))
            return 0;
    return 1;
}

int auth_valid_field(const char *s)
{
    size_t l = strlen(s), i;

    if (l > 128)
        return 0;
    for (i = 0; i < l; i++)
        if (s[i] == ':' || (unsigned char) s[i] < ' ' || s[i] == 0x7f)
            return 0;
    return 1;
}
