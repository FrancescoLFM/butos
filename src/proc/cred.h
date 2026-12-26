#ifndef PROC_CRED_H
#define PROC_CRED_H

#include <include/def.h>

/*
 * Who a process is. The effective ids decide what it may do, the real ones
 * tell who started it, and the saved ones are what it can go back to. The
 * effective user 0 may do everything: there are no finer capabilities.
 */

#define NGROUPS_MAX     32
/* "Leave it alone" in chown and setres*id */
#define ID_NONE         ((uid_t) -1)

struct process;

struct cred {
    uid_t uid, euid, suid;
    gid_t gid, egid, sgid;
    int ngroups;
    gid_t groups[NGROUPS_MAX];  /* supplementary */
};

/* Whether the running process is the superuser */
int is_root(void);
/* Whether gid is the effective group of the running process or a supplementary one */
int in_group(gid_t gid);
/* Whether the running process may see the inside of p: descriptors, working directory */
int may_inspect(const struct process *p);
/* Owner of /proc/<pid> of p: root if p holds more than its user could get */
uid_t proc_owner(const struct process *p);

int cred_setuid(uid_t uid);
int cred_setgid(gid_t gid);
int cred_setresuid(uid_t r, uid_t e, uid_t s);
int cred_setresgid(gid_t r, gid_t e, gid_t s);
/* The new image of p is a program with these set-id bits, owner and group */
void cred_exec(struct process *p, mode_t mode, uid_t uid, gid_t gid);

#endif
