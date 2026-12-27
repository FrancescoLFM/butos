/*
 * accounts TOOL [argument...]: users and groups
 *
 * The tools are small scripts in /usr/sbin ("#!/usr/sbin/accounts adduser"),
 * written when the root had no links. Two families for the same things:
 *
 *   adduser, addgroup, deluser, delgroup      those of busybox: for people
 *   useradd, usermod, userdel, groupadd, groupmod, groupdel     for scripts
 *   chpasswd                                  "user:password" lines from stdin
 */

#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

/* Above it there is only nobody. (FAT32 can only write down those up to 4094) */
#define ID_MAX      60000
#define ID_FIRST    1000
#define SYSTEM_LAST 999
#define SYSTEM_FIRST 100
#define NOLOGIN     "/sbin/nologin"

struct user {
    const char *name;
    long uid;                   /* -1: the first free one */
    const char *group;          /* NULL: one of its own with the same name */
    const char *groups;         /* supplementary, separated by commas */
    const char *gecos, *home, *shell, *hash;
    int system, make_home;
};

static const char *tool;
/* What the messages of err.h start with */
extern char *__progname;

static void __attribute__((noreturn)) usage(const char *text)
{
    fprintf(stderr, "usage: %s %s\n", tool, text);
    exit(2);
}

static long parse_id(const char *s)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s < '0' || *s > '9' || *end || v < 0 || v > ID_MAX)
        errx(1, "invalid id %s (0-%d)", s, ID_MAX);
    return v;
}

static int id_used(struct db *db, long id)
{
    int i;

    for (i = 0; i < db->count; i++) {
        char *f;
        int same;

        if (!db->lines[i] || !strchr(db->lines[i], ':'))
            continue;
        f = db_get(db, i, 2);
        same = *f && strtol(f, NULL, 10) == id;
        free(f);
        if (same)
            return i + 1;
    }
    return 0;
}

/* First id free among both users and groups, so that a user and its group match */
static long free_id(int system)
{
    long id = system ? SYSTEM_FIRST : ID_FIRST, last = system ? SYSTEM_LAST : ID_MAX;

    for (; id <= last; id++)
        if (!id_used(&db_passwd, id) && !id_used(&db_group, id))
            return id;
    errx(1, "no free ids");
}

static void check_name(const char *name)
{
    if (!auth_valid_name(name))
        errx(1, "invalid name '%s': lower case letters, digits, - _ and ., not starting with a digit", name);
}

static void check_field(const char *what, const char *s)
{
    if (s && !auth_valid_field(s))
        errx(1, "invalid %s", what);
}

/* Line of a group given by name or number, or exits */
static int find_group(const char *s)
{
    int line = db_find(&db_group, s);

    if (line < 0 && *s >= '0' && *s <= '9')
        line = id_used(&db_group, parse_id(s)) - 1;
    if (line < 0)
        errx(1, "group %s does not exist", s);
    return line;
}

static int find_user(const char *name)
{
    int line = db_find(&db_passwd, name);

    if (line < 0)
        errx(1, "user %s does not exist", name);
    return line;
}

static long group_id(int line)
{
    char *f = db_get(&db_group, line, 2);
    long v = strtol(f, NULL, 10);

    free(f);
    return v;
}

static long new_group(const char *name, long gid, int system)
{
    char line[128];

    check_name(name);
    if (db_find(&db_group, name) >= 0)
        errx(1, "group %s exists already", name);
    if (gid < 0)
        gid = free_id(system);
    else if (id_used(&db_group, gid))
        errx(1, "group id %ld is taken", gid);
    snprintf(line, sizeof line, "%s:x:%ld:", name, gid);
    db_add(&db_group, line);
    return gid;
}

static void delete_group(int line)
{
    long gid = group_id(line);
    int i;

    for (i = 0; i < db_passwd.count; i++)
        if (db_passwd.lines[i] && strchr(db_passwd.lines[i], ':')) {
            char *f = db_get(&db_passwd, i, 3);

            if (*f && strtol(f, NULL, 10) == gid)
                errx(1, "it is the main group of %s", db_get(&db_passwd, i, 0));
            free(f);
        }
    db_delete(&db_group, line);
}

/* Adds name to every group of the list, or exits before changing any */
static void join_groups(const char *name, const char *list)
{
    char *copy = strdup(list), *g;

    if (!copy)
        err(1, NULL);
    for (g = strtok(copy, ","); g; g = strtok(NULL, ","))
        find_group(g);
    strcpy(copy, list);
    for (g = strtok(copy, ","); g; g = strtok(NULL, ","))
        db_member(find_group(g), name, 1);
    free(copy);
}

/* ---- home directories ---- */

static void copy_file(const char *from, const char *to, mode_t mode, uid_t uid, gid_t gid)
{
    int in = open(from, O_RDONLY | O_CLOEXEC), out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    char buf[4096];
    ssize_t n;

    if (in < 0 || out < 0)
        err(1, "%s", in < 0 ? from : to);
    while ((n = read(in, buf, sizeof buf)) > 0)
        if (write(out, buf, (size_t) n) != n)
            err(1, "%s", to);
    if (n < 0 || fchown(out, uid, gid) < 0 || fchmod(out, mode) < 0 || close(out) < 0)
        err(1, "%s", to);
    close(in);
}

static void copy_tree(const char *from, const char *to, uid_t uid, gid_t gid)
{
    DIR *d = opendir(from);
    struct dirent *e;

    while (d && (e = readdir(d))) {
        char a[PATH_MAX], b[PATH_MAX];
        struct stat st;

        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(a, sizeof a, "%s/%s", from, e->d_name);
        snprintf(b, sizeof b, "%s/%s", to, e->d_name);
        if (lstat(a, &st) < 0)
            err(1, "%s", a);
        if (S_ISDIR(st.st_mode)) {
            if (mkdir(b, 0700) < 0)
                err(1, "%s", b);
            copy_tree(a, b, uid, gid);
            if (chown(b, uid, gid) < 0 || chmod(b, st.st_mode & 0777) < 0)
                err(1, "%s", b);
        } else if (S_ISREG(st.st_mode))
            copy_file(a, b, st.st_mode & 0777, uid, gid);
    }
    if (d)
        closedir(d);
}

static void make_home(const char *home, uid_t uid, gid_t gid)
{
    struct stat st;

    if (lstat(home, &st) == 0) {
        warnx("%s exists already: left as it is", home);
        return;
    }
    if (!strncmp(home, "/home/", 6))
        mkdir("/home", 0755);
    if (mkdir(home, 0700) < 0)
        err(1, "%s", home);
    copy_tree("/etc/skel", home, uid, gid);
    if (chown(home, uid, gid) < 0)
        err(1, "%s", home);
}

/* Without following links, never leaving the directory */
static void remove_tree(const char *path)
{
    struct stat st;

    if (lstat(path, &st) < 0)
        return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;

        while (d && (e = readdir(d))) {
            char p[PATH_MAX];

            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            snprintf(p, sizeof p, "%s/%s", path, e->d_name);
            remove_tree(p);
        }
        if (d)
            closedir(d);
        if (rmdir(path) < 0)
            warn("%s", path);
    } else if (unlink(path) < 0)
        warn("%s", path);
}

/* ---- users ---- */

/* Fills in what u leaves out and adds the entries; uid and gid as they were chosen */
static void new_user(struct user *u, long *gid)
{
    char line[512], *home;

    check_name(u->name);
    check_field("description", u->gecos);
    check_field("home directory", u->home);
    check_field("shell", u->shell);
    if (db_find(&db_passwd, u->name) >= 0)
        errx(1, "user %s exists already", u->name);
    if (u->uid >= 0 && id_used(&db_passwd, u->uid))
        errx(1, "user id %ld is taken", u->uid);
    if (u->home && *u->home != '/')
        errx(1, "the home directory must be an absolute path");
    if (u->shell && access(u->shell, X_OK) < 0)
        warn("%s", u->shell);
    if (u->uid < 0)
        u->uid = free_id(u->system);
    if (u->group)
        *gid = group_id(find_group(u->group));
    else
        *gid = new_group(u->name, id_used(&db_group, u->uid) ? -1 : u->uid, u->system);
    if (!u->home) {
        home = malloc(strlen(u->name) + 7);
        if (!home)
            err(1, NULL);
        sprintf(home, "/home/%s", u->name);
        u->home = home;
    }
    if (!u->shell)
        u->shell = u->system ? NOLOGIN : "/bin/sh";
    snprintf(line, sizeof line, "%s:x:%ld:%ld:%s:%s:%s", u->name, u->uid, *gid, u->gecos ? u->gecos : "", u->home,
             u->shell);
    db_add(&db_passwd, line);
    /* An old entry of a deleted user would be its password */
    {
        int old = db_find(&db_shadow, u->name);

        if (old >= 0)
            db_delete(&db_shadow, old);
    }
    db_set_password(u->name, u->hash ? u->hash : "!");
    if (u->groups)
        join_groups(u->name, u->groups);
}

static void finish_user(struct user *u, long gid)
{
    db_close();
    if (u->make_home)
        make_home(u->home, (uid_t) u->uid, (gid_t) gid);
    auth_log("user %s created (uid %ld)", u->name, u->uid);
}

static int useradd(int argc, char **argv)
{
    static const char text[] = "[-mMr] [-u uid] [-g group] [-G group,...] [-d home] [-s shell] [-c text] [-p hash] user";
    struct user u = { .uid = -1 };
    long gid;
    int c;

    while ((c = getopt(argc, argv, "mMrNu:g:G:d:s:c:p:")) != -1) {
        switch (c) {
        case 'm': u.make_home = 1; break;
        case 'M': u.make_home = 0; break;
        case 'r': u.system = 1; break;
        case 'u': u.uid = parse_id(optarg); break;
        case 'g': u.group = optarg; break;
        case 'G': u.groups = optarg; break;
        case 'd': u.home = optarg; break;
        case 's': u.shell = optarg; break;
        case 'c': u.gecos = optarg; break;
        case 'p': u.hash = optarg; check_field("hash", optarg); break;
        default: usage(text);
        }
    }
    if (argc - optind != 1)
        usage(text);
    u.name = argv[optind];
    db_open();
    new_user(&u, &gid);
    finish_user(&u, gid);
    return 0;
}

static int adduser(int argc, char **argv)
{
    static const char text[] = "[-DHS] [-u uid] [-G group] [-h home] [-s shell] [-g text] user\n       adduser user group";
    struct user u = { .uid = -1, .make_home = 1 };
    int c, ask = 1;
    long gid;

    while ((c = getopt(argc, argv, "DHSu:G:h:s:g:")) != -1) {
        switch (c) {
        case 'D': ask = 0; break;
        case 'H': u.make_home = 0; break;
        case 'S': u.system = 1; ask = 0; break;
        case 'u': u.uid = parse_id(optarg); break;
        case 'G': u.group = optarg; break;
        case 'h': u.home = optarg; break;
        case 's': u.shell = optarg; break;
        case 'g': u.gecos = optarg; break;
        default: usage(text);
        }
    }
    if (argc - optind == 2) {
        db_open();
        find_user(argv[optind]);
        if (!db_member(find_group(argv[optind + 1]), argv[optind], 1))
            errx(1, "%s is already in %s", argv[optind], argv[optind + 1]);
        db_close();
        auth_log("user %s added to group %s", argv[optind], argv[optind + 1]);
        return 0;
    }
    if (argc - optind != 1)
        usage(text);
    u.name = argv[optind];
    /* The password first: with ^C nothing has happened yet */
    if (ask) {
        const char *p;

        if (geteuid() != 0)
            errx(1, "only root can do that");
        check_name(u.name);
        if (getpwnam(u.name))
            errx(1, "user %s exists already", u.name);
        p = auth_new_password(u.name, NULL, 1);
        if (!p)
            errx(1, "user %s not created", u.name);
        u.hash = strdup(auth_hash(p));
    }
    db_open();
    new_user(&u, &gid);
    finish_user(&u, gid);
    if (!u.system)
        printf("User %s created. For administrators: adduser %s wheel\n", u.name, u.name);
    return 0;
}

static int remove_user(const char *name, int remove_home, int force)
{
    int line, i;
    char *home, *group, *uid;

    db_open();
    line = find_user(name);
    uid = db_get(&db_passwd, line, 2);
    home = db_get(&db_passwd, line, 5);
    if (!force && strtol(uid, NULL, 10) == 0)
        errx(1, "%s is the superuser", name);
    db_delete(&db_passwd, line);
    line = db_find(&db_shadow, name);
    if (line >= 0)
        db_delete(&db_shadow, line);
    for (i = 0; i < db_group.count; i++)
        if (db_group.lines[i] && strchr(db_group.lines[i], ':'))
            db_member(i, name, 0);
    /* Its own group, if nobody else is in it */
    line = db_find(&db_group, name);
    if (line >= 0) {
        group = db_get(&db_group, line, 3);
        if (!*group) {
            char *gid = db_get(&db_group, line, 2);
            int used = 0;

            for (i = 0; i < db_passwd.count; i++)
                if (db_passwd.lines[i] && strchr(db_passwd.lines[i], ':') && !strcmp(db_get(&db_passwd, i, 3), gid))
                    used = 1;
            if (!used)
                db_delete(&db_group, line);
        }
    }
    db_close();
    auth_log("user %s deleted", name);
    if (remove_home) {
        struct stat st;

        /* Not one shared with others, or made of system files */
        if (lstat(home, &st) < 0)
            warn("%s", home);
        else if (!S_ISDIR(st.st_mode) || (long) st.st_uid != strtol(uid, NULL, 10) || st.st_uid == 0)
            warnx("%s does not belong to %s: left there", home, name);
        else
            remove_tree(home);
    }
    return 0;
}

static int userdel(int argc, char **argv)
{
    int c, home = 0, force = 0;

    while ((c = getopt(argc, argv, "rf")) != -1) {
        if (c == 'r')
            home = 1;
        else if (c == 'f')
            force = 1;
        else
            usage("[-r] [-f] user");
    }
    if (argc - optind != 1)
        usage("[-r] [-f] user");
    return remove_user(argv[optind], home, force);
}

static int leave_group(const char *user, const char *group)
{
    db_open();
    find_user(user);
    if (!db_member(find_group(group), user, 0))
        errx(1, "%s is not in %s", user, group);
    db_close();
    auth_log("user %s removed from group %s", user, group);
    return 0;
}

static int deluser(int argc, char **argv)
{
    static const char text[] = "[--remove-home] user\n       deluser user group";
    int home = 0;

    if (argc > 1 && (!strcmp(argv[1], "--remove-home") || !strcmp(argv[1], "-r"))) {
        home = 1;
        argc--;
        argv++;
    }
    if (argc == 3 && !home && *argv[1] != '-')
        return leave_group(argv[1], argv[2]);
    if (argc != 2 || *argv[1] == '-')
        usage(text);
    return remove_user(argv[1], home, 0);
}

static int usermod(int argc, char **argv)
{
    static const char text[] = "[-c text] [-d home [-m]] [-s shell] [-u uid] [-g group] [-G group,... [-a]] [-L | -U] user";
    const char *gecos = NULL, *home = NULL, *shell = NULL, *group = NULL, *groups = NULL, *name;
    int c, move = 0, add = 0, lock = 0, unlock = 0, line, i;
    char num[16], *old_home, *hash;
    long uid = -1;

    while ((c = getopt(argc, argv, "c:d:ms:u:g:G:aLU")) != -1) {
        switch (c) {
        case 'c': gecos = optarg; break;
        case 'd': home = optarg; break;
        case 'm': move = 1; break;
        case 's': shell = optarg; break;
        case 'u': uid = parse_id(optarg); break;
        case 'g': group = optarg; break;
        case 'G': groups = optarg; break;
        case 'a': add = 1; break;
        case 'L': lock = 1; break;
        case 'U': unlock = 1; break;
        default: usage(text);
        }
    }
    if (argc - optind != 1 || (move && !home) || (add && !groups) || (lock && unlock))
        usage(text);
    name = argv[optind];
    check_field("description", gecos);
    check_field("home directory", home);
    check_field("shell", shell);
    if (home && *home != '/')
        errx(1, "the home directory must be an absolute path");
    db_open();
    line = find_user(name);
    old_home = db_get(&db_passwd, line, 5);
    if (gecos)
        db_set(&db_passwd, line, 4, gecos);
    if (home)
        db_set(&db_passwd, line, 5, home);
    if (shell)
        db_set(&db_passwd, line, 6, shell);
    if (uid >= 0) {
        if (id_used(&db_passwd, uid) && id_used(&db_passwd, uid) != line + 1)
            errx(1, "user id %ld is taken", uid);
        snprintf(num, sizeof num, "%ld", uid);
        db_set(&db_passwd, line, 2, num);
        warnx("files of %s keep the old owner: use chown -R", name);
    }
    if (group) {
        snprintf(num, sizeof num, "%ld", group_id(find_group(group)));
        db_set(&db_passwd, line, 3, num);
    }
    if (groups) {
        if (!add)
            for (i = 0; i < db_group.count; i++)
                if (db_group.lines[i] && strchr(db_group.lines[i], ':'))
                    db_member(i, name, 0);
        join_groups(name, groups);
    }
    if (lock || unlock) {
        int s = db_find(&db_shadow, name);
        char buf[PASSWORD_MAX];

        hash = s < 0 ? "*" : db_get(&db_shadow, s, 1);
        if (unlock && *hash == '!' && !hash[1])
            errx(1, "%s has no password to unlock: use passwd", name);
        if (lock && *hash != '!') {
            snprintf(buf, sizeof buf, "!%s", hash);
            db_set_password(name, buf);
        } else if (unlock && *hash == '!')
            db_set_password(name, hash + 1);
    }
    db_close();
    if (move && strcmp(home, old_home) && rename(old_home, home) < 0)
        err(1, "%s", old_home);
    auth_log("user %s modified", name);
    return 0;
}

/* ---- groups ---- */

static int groupadd(int argc, char **argv)
{
    int c, system = 0;
    long gid = -1;

    while ((c = getopt(argc, argv, "g:rS")) != -1) {
        if (c == 'g')
            gid = parse_id(optarg);
        else if (c == 'r' || c == 'S')
            system = 1;
        else
            usage("[-r] [-g gid] group");
    }
    if (argc - optind == 2 && !strcmp(tool, "addgroup")) {
        char *a[] = { argv[0], argv[optind], argv[optind + 1], NULL };

        optind = 1;
        return adduser(3, a);
    }
    if (argc - optind != 1)
        usage("[-r] [-g gid] group");
    db_open();
    gid = new_group(argv[optind], gid, system);
    db_close();
    auth_log("group %s created (gid %ld)", argv[optind], gid);
    return 0;
}

static int groupdel(int argc, char **argv)
{
    if (argc == 3 && !strcmp(tool, "delgroup"))
        return leave_group(argv[1], argv[2]);
    if (argc != 2 || *argv[1] == '-')
        usage(!strcmp(tool, "delgroup") ? "[user] group" : "group");
    db_open();
    if (db_find(&db_group, argv[1]) < 0)
        errx(1, "group %s does not exist", argv[1]);
    delete_group(db_find(&db_group, argv[1]));
    db_close();
    auth_log("group %s deleted", argv[1]);
    return 0;
}

static int groupmod(int argc, char **argv)
{
    const char *name = NULL;
    int c, line, i;
    long gid = -1;

    while ((c = getopt(argc, argv, "g:n:")) != -1) {
        if (c == 'g')
            gid = parse_id(optarg);
        else if (c == 'n')
            name = optarg;
        else
            usage("[-g gid] [-n name] group");
    }
    if (argc - optind != 1 || (!name && gid < 0))
        usage("[-g gid] [-n name] group");
    db_open();
    line = db_find(&db_group, argv[optind]);
    if (line < 0)
        errx(1, "group %s does not exist", argv[optind]);
    if (name) {
        check_name(name);
        if (db_find(&db_group, name) >= 0)
            errx(1, "group %s exists already", name);
    }
    if (gid >= 0) {
        char num[16], *old = db_get(&db_group, line, 2);

        if (id_used(&db_group, gid))
            errx(1, "group id %ld is taken", gid);
        snprintf(num, sizeof num, "%ld", gid);
        for (i = 0; i < db_passwd.count; i++)
            if (db_passwd.lines[i] && strchr(db_passwd.lines[i], ':') && !strcmp(db_get(&db_passwd, i, 3), old))
                db_set(&db_passwd, i, 3, num);
        db_set(&db_group, line, 2, num);
    }
    if (name)
        db_set(&db_group, line, 0, name);
    db_close();
    auth_log("group %s modified", argv[optind]);
    return 0;
}

/* ---- passwords ---- */

static int chpasswd(int argc, char **argv)
{
    char *line = NULL, *p;
    size_t cap = 0;
    ssize_t n;
    int encrypted = argc == 2 && !strcmp(argv[1], "-e"), count = 0;

    if (argc != 1 && !encrypted)
        usage("[-e] < file");
    db_open();
    while ((n = getline(&line, &cap, stdin)) > 0) {
        count++;
        line[strcspn(line, "\n")] = 0;
        p = strchr(line, ':');
        if (!p || !p[1])
            errx(1, "line %d: not user:password. Nothing was changed", count);
        *p++ = 0;
        if (db_find(&db_passwd, line) < 0)
            errx(1, "line %d: user %s does not exist. Nothing was changed", count, line);
        if (encrypted)
            check_field("hash", p);
        db_set_password(line, encrypted ? p : auth_hash(p));
        auth_log("password of %s changed by chpasswd", line);
        explicit_bzero(p, strlen(p));
    }
    db_close();
    return 0;
}

static const struct {
    const char *name;
    int (*run)(int argc, char **argv);
} tools[] = {
    { "adduser", adduser }, { "addgroup", groupadd }, { "deluser", deluser }, { "delgroup", groupdel },
    { "useradd", useradd }, { "usermod", usermod }, { "userdel", userdel }, { "groupadd", groupadd },
    { "groupmod", groupmod }, { "groupdel", groupdel }, { "chpasswd", chpasswd },
};

int main(int argc, char **argv)
{
    size_t i;

    if (argc > 1) {
        for (i = 0; i < sizeof tools / sizeof *tools; i++)
            if (!strcmp(argv[1], tools[i].name)) {
                argc--;
                argv++;
                /* As a script the arguments start with its path */
                if (argc > 1 && *argv[1] == '/' && !strcmp(strrchr(argv[1], '/') + 1, argv[0])) {
                    argv[1] = argv[0];
                    argc--;
                    argv++;
                }
                tool = tools[i].name;
                __progname = program_invocation_name = program_invocation_short_name = (char *) tool;
                return tools[i].run(argc, argv);
            }
    }
    fprintf(stderr, "usage: accounts tool [argument...]\nTools:");
    for (i = 0; i < sizeof tools / sizeof *tools; i++)
        fprintf(stderr, " %s", tools[i].name);
    fputc('\n', stderr);
    return 2;
}
