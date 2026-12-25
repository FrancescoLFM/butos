/*
 * id [user]: print user and group ids
 * id -G [-n] [user] | id -g [-nr] [user] | id -u [-nr] [user]
 * -n prints names instead of numbers, -r the real instead of effective ids.
 */

#include <err.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "id [user]\n       id -G [-n] [user]\n       id -g [-nr] [user]\n       id -u [-nr] [user]"

int main(int argc, char *argv[])
{
    int c, opt_u = 0, opt_g = 0, opt_G = 0, names = 0, real = 0, ngroups = 0;
    uid_t uid, euid;
    gid_t gid, egid, groups[64];
    struct passwd *pw = NULL;

    while ((c = getopt(argc, argv, "Ggnru")) != -1) {
        switch (c) {
        case 'G': opt_G = 1; break;
        case 'g': opt_g = 1; break;
        case 'n': names = 1; break;
        case 'r': real = 1; break;
        case 'u': opt_u = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (opt_u + opt_g + opt_G > 1 || argc - optind > 1 || ((names || real) && !(opt_u || opt_g || opt_G)))
        cu_usage(1, USAGE);

    if (optind < argc) {
        uid_t u;
        pw = getpwnam(argv[optind]);
        if (pw == NULL && cu_parse_uid(argv[optind], &u) == 0)
            pw = getpwuid(u);
        if (pw == NULL)
            errx(1, "%s: no such user", argv[optind]);
        uid = euid = pw->pw_uid;
        gid = egid = pw->pw_gid;
        ngroups = 64;
        if (getgrouplist(pw->pw_name, gid, groups, &ngroups) < 0)
            ngroups = 64;
    } else {
        uid = getuid();
        euid = geteuid();
        gid = getgid();
        egid = getegid();
        groups[0] = egid;
        ngroups = getgroups(63, groups + 1);
        ngroups = ngroups < 0 ? 1 : ngroups + 1;
    }

    if (opt_u) {
        uid_t v = real ? uid : euid;
        if (names)
            puts(cu_user_name(v));
        else
            printf("%u\n", (unsigned) v);
        return cu_finish(0);
    }
    if (opt_g) {
        gid_t v = real ? gid : egid;
        if (names)
            puts(cu_group_name(v));
        else
            printf("%u\n", (unsigned) v);
        return cu_finish(0);
    }

    /* Drop duplicates from the group list (keep the first) */
    {
        int n = 0;
        for (int i = 0; i < ngroups; i++) {
            int dup = 0;
            for (int j = 0; j < n; j++)
                dup |= groups[j] == groups[i];
            if (!dup)
                groups[n++] = groups[i];
        }
        ngroups = n;
    }
    if (opt_G) {
        for (int i = 0; i < ngroups; i++) {
            if (i)
                putchar(' ');
            if (names)
                fputs(cu_group_name(groups[i]), stdout);
            else
                printf("%u", (unsigned) groups[i]);
        }
        putchar('\n');
        return cu_finish(0);
    }

    printf("uid=%u(%s)", (unsigned) uid, cu_user_name(uid));
    printf(" gid=%u(%s)", (unsigned) gid, cu_group_name(gid));
    if (euid != uid)
        printf(" euid=%u(%s)", (unsigned) euid, cu_user_name(euid));
    if (egid != gid)
        printf(" egid=%u(%s)", (unsigned) egid, cu_group_name(egid));
    printf(" groups=");
    for (int i = 0; i < ngroups; i++)
        printf("%s%u(%s)", i ? "," : "", (unsigned) groups[i], cu_group_name(groups[i]));
    putchar('\n');
    return cu_finish(0);
}
