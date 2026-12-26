/*
 * passwd [user]: change a password (set-user-ID root)
 * passwd -d user: remove it: the account can only be used at the console
 * passwd -l | -u user: lock, unlock the password
 * passwd -S [user]: name, state (P set, L locked, NP none), date of the last change
 */

#include <err.h>
#include <shadow.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "auth.h"

static void usage(void)
{
    fprintf(stderr, "usage: passwd [-d | -l | -u | -S] [user]\n");
    _exit(1);
}

static int status(const struct passwd *pw)
{
    static const char *const names[] = { [AUTH_SET] = "P", [AUTH_NONE] = "NP", [AUTH_LOCKED] = "L" };
    struct spwd *sp = getspnam(pw->pw_name);
    char day[16] = "-";

    if (sp && sp->sp_lstchg > 0) {
        time_t t = (time_t) sp->sp_lstchg * 86400;

        strftime(day, sizeof day, "%Y-%m-%d", gmtime(&t));
    }
    printf("%s %s %s\n", pw->pw_name, names[auth_state(pw)], day);
    return 0;
}

/* The hash with or without the mark of a locked password */
static int lock(const char *name, int on)
{
    int line = db_find(&db_shadow, name);
    char *h = line < 0 ? "*" : db_get(&db_shadow, line, 1), buf[PASSWORD_MAX];

    if (on) {
        if (*h == '!') {
            printf("The password of %s is already locked.\n", name);
            return 0;
        }
        snprintf(buf, sizeof buf, "!%s", h);
    } else {
        if (*h != '!') {
            printf("The password of %s is not locked.\n", name);
            return 0;
        }
        if (!h[1])
            errx(1, "without the lock %s would have no password: set one, or use passwd -d", name);
        snprintf(buf, sizeof buf, "%s", h + 1);
    }
    db_set_password(name, buf);
    db_close();
    auth_log("password of %s %s", name, on ? "locked" : "unlocked");
    return 0;
}

int main(int argc, char *argv[])
{
    struct passwd *me = auth_whoami(), *pw;
    int root = getuid() == 0, c, op = 0;
    static char old[PASSWORD_MAX], hash[PASSWORD_MAX];
    const char *p;

    while ((c = getopt(argc, argv, "dluS")) != -1) {
        if (c == '?' || op)
            usage();
        op = c;
    }
    if (argc - optind > 1)
        usage();
    if (geteuid() != 0)
        errx(1, "this program must be set-user-ID root");
    pw = me;
    if (optind < argc) {
        pw = getpwnam(argv[optind]);
        if (!pw)
            errx(1, "user %s does not exist", argv[optind]);
        pw = auth_copy_pw(pw);
    }
    if (!root && (pw->pw_uid != me->pw_uid || (op && op != 'S')))
        errx(1, "only root can do that");
    if (op == 'S')
        return status(pw);

    if (!op) {
        fprintf(stderr, "Changing the password of %s\n", pw->pw_name);
        if (!root) {
            int state = auth_state(pw);

            if (state == AUTH_LOCKED)
                errx(1, "the password of %s is locked: ask root", pw->pw_name);
            if (state == AUTH_SET) {
                p = auth_read_password("Current password: ", 2, 0);
                if (!p)
                    errx(1, "password unchanged");
                strcpy(old, p);
                if (!auth_check(pw, old)) {
                    auth_log("%s: wrong current password", pw->pw_name);
                    sleep(2);
                    errx(1, "wrong password");
                }
            }
        }
        p = auth_new_password(pw->pw_name, *old ? old : NULL, root);
        if (!p)
            errx(1, "password unchanged");
        strcpy(hash, auth_hash(p));
    }

    db_open();
    if (db_find(&db_passwd, pw->pw_name) < 0)
        errx(1, "%s is not in /etc/passwd", pw->pw_name);
    if (op == 'l' || op == 'u')
        return lock(pw->pw_name, op == 'l');
    db_set_password(pw->pw_name, hash);
    db_close();
    auth_log("password of %s %s by %s", pw->pw_name, op ? "removed" : "changed", me->pw_name);
    fprintf(stderr, op ? "Password removed.\n" : "Password changed.\n");
    return 0;
}
