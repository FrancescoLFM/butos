#ifndef _MNTENT_H
#define _MNTENT_H

#include <features.h>
#include <stdio.h>

#define MOUNTED         "/proc/mounts"
#define MNTTAB          "/etc/fstab"
#define _PATH_MOUNTED   MOUNTED
#define _PATH_MNTTAB    MNTTAB

#define MNTTYPE_IGNORE  "ignore"
#define MNTTYPE_SWAP    "swap"
#define MNTOPT_DEFAULTS "defaults"
#define MNTOPT_RO       "ro"
#define MNTOPT_RW       "rw"
#define MNTOPT_NOSUID   "nosuid"
#define MNTOPT_SUID     "suid"
#define MNTOPT_NOAUTO   "noauto"

struct mntent {
    char *mnt_fsname;
    char *mnt_dir;
    char *mnt_type;
    char *mnt_opts;
    int mnt_freq;
    int mnt_passno;
};

__BEGIN_DECLS

FILE *setmntent(const char *, const char *);
struct mntent *getmntent(FILE *);
struct mntent *getmntent_r(FILE *__b_restrict, struct mntent *__b_restrict, char *__b_restrict, int);
int addmntent(FILE *__b_restrict, const struct mntent *__b_restrict);
int endmntent(FILE *);
char *hasmntopt(const struct mntent *, const char *);

__END_DECLS

#endif
