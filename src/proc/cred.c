#include <proc/cred.h>
#include <proc/proc.h>
#include <butos/errno.h>
#include <butos/stat.h>

int is_root(void)
{
    return current->cred.euid == 0;
}

int in_group(gid_t gid)
{
    const struct cred *c = &current->cred;

    if (gid == c->egid)
        return 1;
    for (int i = 0; i < c->ngroups; i++)
        if (c->groups[i] == gid)
            return 1;

    return 0;
}

uid_t proc_owner(const struct process *p)
{
    return p->nodump ? 0 : p->cred.euid;
}

int may_inspect(const struct process *p)
{
    return p == current || is_root() || (!p->nodump && p->cred.euid == current->cred.euid);
}

/* Memory and descriptors may come from the old identity: until the next exec
   the new one gives no right to look at them */
static void changed(const struct cred *old)
{
    const struct cred *c = &current->cred;

    if (c->euid != old->euid || c->egid != old->egid || c->uid != old->uid || c->gid != old->gid)
        current->nodump = 1;
}

/* Unprivileged processes can only move among the ids they have */
static int may_take(uid_t id, uid_t a, uid_t b, uid_t c)
{
    return id == ID_NONE || is_root() || id == a || id == b || id == c;
}

int cred_setuid(uid_t uid)
{
    struct cred *c = &current->cred, old = *c;

    if (uid == ID_NONE)
        return -EINVAL;
    if (is_root())
        c->uid = c->euid = c->suid = uid;
    else if (uid == c->uid || uid == c->suid)
        c->euid = uid;
    else
        return -EPERM;
    changed(&old);

    return 0;
}

int cred_setgid(gid_t gid)
{
    struct cred *c = &current->cred, old = *c;

    if (gid == ID_NONE)
        return -EINVAL;
    if (is_root())
        c->gid = c->egid = c->sgid = gid;
    else if (gid == c->gid || gid == c->sgid)
        c->egid = gid;
    else
        return -EPERM;
    changed(&old);

    return 0;
}

int cred_setresuid(uid_t r, uid_t e, uid_t s)
{
    struct cred *c = &current->cred, old = *c;

    if (!may_take(r, old.uid, old.euid, old.suid) || !may_take(e, old.uid, old.euid, old.suid) ||
        !may_take(s, old.uid, old.euid, old.suid))
        return -EPERM;
    c->uid = r == ID_NONE ? old.uid : r;
    c->euid = e == ID_NONE ? old.euid : e;
    c->suid = s == ID_NONE ? old.suid : s;
    changed(&old);

    return 0;
}

int cred_setresgid(gid_t r, gid_t e, gid_t s)
{
    struct cred *c = &current->cred, old = *c;

    if (!may_take(r, old.gid, old.egid, old.sgid) || !may_take(e, old.gid, old.egid, old.sgid) ||
        !may_take(s, old.gid, old.egid, old.sgid))
        return -EPERM;
    c->gid = r == ID_NONE ? old.gid : r;
    c->egid = e == ID_NONE ? old.egid : e;
    c->sgid = s == ID_NONE ? old.sgid : s;
    changed(&old);

    return 0;
}

void cred_exec(struct process *p, mode_t mode, uid_t uid, gid_t gid)
{
    struct cred *c = &p->cred;

    if (mode & S_ISUID)
        c->euid = uid;
    /* Without the execute bit of the group, S_ISGID means something else */
    if ((mode & (S_ISGID | S_IXGRP)) == (S_ISGID | S_IXGRP))
        c->egid = gid;
    c->suid = c->euid;
    c->sgid = c->egid;
    p->nodump = c->euid != c->uid || c->egid != c->gid;
}
