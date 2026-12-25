/* User and group names */

#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

/* One entry caches: ls -l asks for the same ids over and over */
const char *cu_user_name(uid_t uid)
{
    static char name[64];
    static uid_t cached = (uid_t) -1;
    static int valid;
    struct passwd *pw;

    if (valid && cached == uid)
        return name;
    pw = getpwuid(uid);
    if (pw != NULL)
        snprintf(name, sizeof name, "%s", pw->pw_name);
    else
        snprintf(name, sizeof name, "%u", (unsigned) uid);
    cached = uid;
    valid = 1;
    return name;
}

const char *cu_group_name(gid_t gid)
{
    static char name[64];
    static gid_t cached = (gid_t) -1;
    static int valid;
    struct group *gr;

    if (valid && cached == gid)
        return name;
    gr = getgrgid(gid);
    if (gr != NULL)
        snprintf(name, sizeof name, "%s", gr->gr_name);
    else
        snprintf(name, sizeof name, "%u", (unsigned) gid);
    cached = gid;
    valid = 1;
    return name;
}

static int number(const char *s, unsigned *out)
{
    char *end;
    unsigned long v;

    if (*s < '0' || *s > '9')
        return -1;
    v = strtoul(s, &end, 10);
    if (*end != '\0')
        return -1;
    *out = (unsigned) v;
    return 0;
}

int cu_parse_uid(const char *s, uid_t *out)
{
    struct passwd *pw = getpwnam(s);
    unsigned v;

    if (pw != NULL) {
        *out = pw->pw_uid;
        return 0;
    }
    if (number(s, &v) < 0)
        return -1;
    *out = v;
    return 0;
}

int cu_parse_gid(const char *s, gid_t *out)
{
    struct group *gr = getgrnam(s);
    unsigned v;

    if (gr != NULL) {
        *out = gr->gr_gid;
        return 0;
    }
    if (number(s, &v) < 0)
        return -1;
    *out = v;
    return 0;
}
