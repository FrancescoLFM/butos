#include <fs/vfs.h>
#include <fs/inotify.h>
#include <fs/namei.h>
#include <fs/blk.h>
#include <drivers/tty.h>
#include <proc/proc.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/kheap.h>
#include <mm/vmobj.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>
#include <butos/fcntl.h>
#include <butos/dirent.h>
#include <butos/mount.h>
#include <butos/poll.h>
#include <butos/ioctl.h>

#define VHASH_SIZE      256

struct mount *mount_list;
static struct mount *root_mount;
static struct vnode *vhash[VHASH_SIZE];
static struct vnode *vall;
static uint32_t next_anon_dev = 1;

static const struct fs_type *const fs_types[] = {
    &ext2_fs_type, &fat32_fs_type, &tmpfs_fs_type, &procfs_fs_type, &devfs_fs_type,
};

/* ---- vnode cache ---- */

static unsigned vhash_key(struct mount *m, uint32_t ino)
{
    return (unsigned) ((((uintptr_t) m) >> 4) ^ (ino * 2654435761u)) % VHASH_SIZE;
}

static void vhash_insert(struct vnode *vp)
{
    unsigned k = vhash_key(vp->mnt, vp->ino);

    vp->hash_next = vhash[k];
    vhash[k] = vp;
}

static void vhash_remove(struct vnode *vp)
{
    struct vnode **link = &vhash[vhash_key(vp->mnt, vp->ino)];

    for (; *link != NULL; link = &(*link)->hash_next) {
        if (*link == vp) {
            *link = vp->hash_next;
            break;
        }
    }
    vp->hash_next = NULL;
}

struct vnode *vnode_find(struct mount *m, uint32_t ino)
{
    for (struct vnode *vp = vhash[vhash_key(m, ino)]; vp != NULL; vp = vp->hash_next)
        if (vp->mnt == m && vp->ino == ino)
            return vnode_get(vp);

    return NULL;
}

struct vnode *vnode_new(struct mount *m, uint32_t ino, mode_t mode, const struct vnode_ops *ops, void *priv)
{
    struct vnode *vp = kcalloc(1, sizeof(*vp));

    if (vp == NULL)
        return NULL;
    vp->refcount = 1;
    vp->mnt = m;
    vp->ino = ino;
    vp->mode = mode;
    vp->ops = ops;
    vp->priv = priv;
    vhash_insert(vp);
    vp->all_next = vall;
    if (vall != NULL)
        vall->all_prev = vp;
    vall = vp;

    return vp;
}

struct vnode *vnode_get(struct vnode *vp)
{
    vp->refcount++;
    return vp;
}

void vnode_put(struct vnode *vp)
{
    if (vp == NULL || --vp->refcount > 0)
        return;
    if (!vp->unlinked)
        vhash_remove(vp);
    if (vp->all_prev != NULL)
        vp->all_prev->all_next = vp->all_next;
    else
        vall = vp->all_next;
    if (vp->all_next != NULL)
        vp->all_next->all_prev = vp->all_prev;
    if (vp->ops->inactive != NULL)
        vp->ops->inactive(vp);
    kfree(vp);
}

void vnode_rehash(struct vnode *vp, uint32_t ino)
{
    if (!vp->unlinked)
        vhash_remove(vp);
    vp->ino = ino;
    if (!vp->unlinked)
        vhash_insert(vp);
}

void vnode_unhash(struct vnode *vp)
{
    if (vp->unlinked)
        return;
    vhash_remove(vp);
    vp->unlinked = 1;
}

/* ---- helpers ---- */

struct vnode *vfs_root(void)
{
    return vnode_get(root_mount->root);
}

struct vnode *vfs_cwd(struct process *p)
{
    if (p == NULL || p->cwd == NULL)
        return vfs_root();

    return vnode_get(p->cwd);
}

unsigned char mode_to_dtype(mode_t mode)
{
    switch (mode & S_IFMT) {
    case S_IFDIR:   return DT_DIR;
    case S_IFREG:   return DT_REG;
    case S_IFLNK:   return DT_LNK;
    case S_IFCHR:   return DT_CHR;
    case S_IFBLK:   return DT_BLK;
    case S_IFIFO:   return DT_FIFO;
    case S_IFSOCK:  return DT_SOCK;
    default:        return DT_UNKNOWN;
    }
}

int vfs_getattr(struct vnode *vp, struct stat *st)
{
    int err;

    memset(st, 0, sizeof(*st));
    st->st_ino = vp->ino;
    st->st_mode = vp->mode;
    st->st_uid = vp->uid;
    st->st_gid = vp->gid;
    st->st_nlink = 1;
    st->st_rdev = vp->rdev;
    st->st_blksize = 512;
    if (vp->ops->getattr != NULL) {
        err = vp->ops->getattr(vp, st);
        if (err)
            return err;
    }
    st->st_dev = vp->mnt->dev;

    return 0;
}

static int rdonly(struct vnode *vp)
{
    return (vp->mnt->flags & MS_RDONLY) != 0;
}

/* ---- permissions ---- */

int vfs_permission(struct vnode *vp, int mask)
{
    const struct cred *c = &current->cred;
    mode_t bits = vp->mode;

    if (vp->ops->permission != NULL)
        return vp->ops->permission(vp, mask);
    /* The superuser does everything, but a program must be one for somebody */
    if (c->euid == 0)
        return (mask & X_OK) && !S_ISDIR(vp->mode) && !(vp->mode & 0111) ? -EACCES : 0;
    if (c->euid == vp->uid)
        bits >>= 6;
    else if (in_group(vp->gid))
        bits >>= 3;

    return (bits & (mode_t) mask) == (mode_t) mask ? 0 : -EACCES;
}

static int is_owner(struct vnode *vp)
{
    return is_root() || current->cred.euid == vp->uid;
}

/* Whether names can be added to dir */
static int may_add(struct vnode *dir)
{
    return vfs_permission(dir, W_OK | X_OK);
}

/* Whether vp, an entry of dir, can be removed. In a sticky directory only by its owner */
static int may_remove(struct vnode *dir, struct vnode *vp)
{
    int err = may_add(dir);

    if (!err && (dir->mode & S_ISVTX) && !is_owner(vp) && !is_owner(dir))
        err = -EPERM;

    return err;
}

void vfs_new_attr(struct vnode *dir, mode_t mode, struct vattr *va)
{
    memset(va, 0, sizeof(*va));
    va->mask = VA_MODE | VA_OWNER;
    va->mode = mode & 07777;
    va->uid = current->cred.euid;
    va->gid = current->cred.egid;
    /* Everything below a set-group-ID directory belongs to its group */
    if (dir->mode & S_ISGID) {
        va->gid = dir->gid;
        if (S_ISDIR(mode))
            va->mode |= S_ISGID;
    }
    if (!S_ISDIR(mode) && !is_root() && !in_group(va->gid))
        va->mode &= ~S_ISGID;
}

/* Checks a change and completes it for the filesystem */
int vfs_fsetattr(struct vnode *vp, const struct vattr *want)
{
    struct vattr va = *want;

    if (rdonly(vp))
        return -EROFS;
    if ((va.mask & VA_NOW) && !is_owner(vp) && !vfs_permission(vp, W_OK))
        ;   /* touch */
    else if (!is_owner(vp))
        return -EPERM;
    if (va.mask & VA_OWNER) {
        if (va.uid == ID_NONE)
            va.uid = vp->uid;
        if (va.gid == ID_NONE)
            va.gid = vp->gid;
        /* Files can't be given away, but for one's own groups */
        if (!is_root() && (va.uid != vp->uid || (va.gid != vp->gid && !in_group(va.gid))))
            return -EPERM;
        if (!(va.mask & VA_MODE)) {
            va.mode = vp->mode & 07777;
            if (!S_ISDIR(vp->mode))
                va.mode &= ~((mode_t) S_ISUID | ((va.mode & S_IXGRP) ? S_ISGID : 0));
            if (va.mode != (vp->mode & 07777))
                va.mask |= VA_MODE;
        }
    } else if (va.mask & VA_MODE) {
        if (!is_root() && !in_group(vp->gid) && !S_ISDIR(vp->mode))
            va.mode &= ~(mode_t) S_ISGID;
    }
    if (vp->ops->setattr == NULL)
        return -EPERM;

    return vp->ops->setattr(vp, &va);
}

/* A program modified by somebody without privileges doesn't keep its set-id bits */
static void drop_setid(struct vnode *vp)
{
    struct vattr va = { .mask = VA_MODE };

    if (!(vp->mode & (S_ISUID | S_ISGID)) || is_root() || !S_ISREG(vp->mode) || vp->ops->setattr == NULL)
        return;
    va.mode = vp->mode & 07777 & ~((mode_t) S_ISUID | S_ISGID);
    vp->ops->setattr(vp, &va);
}

int vfs_vstatvfs(struct vnode *vp, struct statvfs *st)
{
    struct mount *m = vp->mnt;
    int err;

    memset(st, 0, sizeof(*st));
    st->f_bsize = st->f_frsize = 512;
    st->f_namemax = NAME_MAX;
    if (m->ops != NULL && m->ops->statvfs != NULL) {
        err = m->ops->statvfs(m, st);
        if (err)
            return err;
    }
    st->f_fsid = m->dev;
    st->f_flag |= (m->flags & MS_RDONLY) ? ST_RDONLY : 0;
    strncpy(st->f_fstype, m->type->name, sizeof(st->f_fstype) - 1);

    return 0;
}

/* ---- generic file ops of vnodes ---- */

static ssize_t vf_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct vnode *vp = f->vnode;
    ssize_t r;

    if (S_ISDIR(vp->mode))
        return -EISDIR;
    if (vp->ops->read == NULL)
        return -EINVAL;
    if (*pos < 0)
        return -EINVAL;
    vmobj_flush(vp);
    r = vp->ops->read(vp, f, buf, n, *pos);
    if (r > 0) {
        *pos += r;
        inotify_file(f, IN_ACCESS);
    }

    return r;
}

static ssize_t vf_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct vnode *vp = f->vnode;
    struct stat st;
    ssize_t r;

    if (vp->ops->write == NULL)
        return -EINVAL;
    if (f->flags & O_APPEND) {
        r = vfs_getattr(vp, &st);
        if (r)
            return r;
        *pos = st.st_size;
    }
    if (*pos < 0)
        return -EINVAL;
    if (n > (size_t) (0x7FFFFFFF - *pos))
        n = (size_t) (0x7FFFFFFF - *pos);
    if (n == 0)
        return -EFBIG;
    drop_setid(vp);
    if (vp->obj != NULL && vfs_getattr(vp, &st) == 0 && *pos > st.st_size)
        vmobj_truncated(vp, (uint32_t) st.st_size);
    r = vp->ops->write(vp, f, buf, n, *pos);
    if (r > 0) {
        vmobj_written(vp, (uint32_t) *pos, buf, (size_t) r);
        *pos += r;
        inotify_file(f, IN_MODIFY);
    }

    return r;
}

static int vf_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct stat st;
    int n, err;

    if (request == FIONREAD && S_ISREG(f->vnode->mode)) {
        err = vfs_getattr(f->vnode, &st);
        if (err)
            return err;
        n = st.st_size > f->offset ? (int) (st.st_size - f->offset) : 0;
        return copy_to_user((void *) arg, &n, sizeof(n)) ? -EFAULT : 0;
    }

    return -ENOTTY;
}

static int vf_poll(struct file *f, int events)
{
    (void) f;
    return events & (POLLIN | POLLOUT);
}

struct getdents_ctx {
    void *buf;
    size_t size, used;
    int full;
};

static int getdents_fill(void *ctx, const char *name, uint32_t ino, unsigned char type, off_t next)
{
    struct getdents_ctx *c = ctx;

    if (dirent_emit(c->buf, c->size, &c->used, ino ? ino : 1, (uint32_t) next, type, name)) {
        c->full = 1;
        return 1;
    }

    return 0;
}

static int vf_getdents(struct file *f, void *buf, size_t n)
{
    struct vnode *vp = f->vnode;
    struct getdents_ctx ctx = { buf, n, 0, 0 };
    off_t pos = f->offset;
    int err = 0;

    if (!S_ISDIR(vp->mode) || vp->ops->readdir == NULL)
        return -ENOTDIR;
    if (pos == 0) {
        if (getdents_fill(&ctx, ".", vp->ino, DT_DIR, 1))
            return -EINVAL;
        pos = 1;
    }
    if (pos == 1) {
        struct vnode *parent;
        uint32_t ino = vp->ino;

        if (vfs_lookup(vp, "..", &parent) == 0) {
            ino = parent->ino;
            vnode_put(parent);
        }
        if (getdents_fill(&ctx, "..", ino, DT_DIR, 2) == 0)
            pos = 2;
    }
    if (pos >= 2 && !ctx.full)
        err = vp->ops->readdir(vp, &pos, getdents_fill, &ctx);
    f->offset = pos;
    if (err && ctx.used == 0)
        return err;
    if (ctx.used == 0 && ctx.full)
        return -EINVAL;

    return (int) ctx.used;
}

int vnode_file_stat(struct file *f, struct stat *st)
{
    return vfs_getattr(f->vnode, st);
}

static int vnode_truncate(struct vnode *vp, off_t length)
{
    struct stat st;
    int err;

    if (vp->obj == NULL)
        return vp->ops->truncate(vp, length);
    err = vfs_getattr(vp, &st);
    if (!err)
        err = vp->ops->truncate(vp, length);
    if (!err)
        vmobj_truncated(vp, (uint32_t) MIN(length, st.st_size));

    return err;
}

static int vf_truncate(struct file *f, off_t length)
{
    struct vnode *vp = f->vnode;
    int err;

    if (S_ISDIR(vp->mode))
        return -EISDIR;
    if (!S_ISREG(vp->mode) || vp->ops->truncate == NULL)
        return -EINVAL;
    if (rdonly(vp))
        return -EROFS;
    drop_setid(vp);
    err = vnode_truncate(vp, length);
    if (!err)
        inotify_file(f, IN_MODIFY);

    return err;
}

static int vf_fsync(struct file *f)
{
    struct vnode *vp = f->vnode;
    int err = vmobj_flush(vp);

    if (err < 0)
        return err;
    if (vp->ops->fsync != NULL)
        return vp->ops->fsync(vp);
    if (vp->mnt->ops != NULL && vp->mnt->ops->sync != NULL)
        return vp->mnt->ops->sync(vp->mnt);

    return 0;
}

static void vf_close(struct file *f)
{
    inotify_file(f, (f->flags & O_ACCMODE) == O_RDONLY ? IN_CLOSE_NOWRITE : IN_CLOSE_WRITE);
    if (f->vnode->ops->close != NULL)
        f->vnode->ops->close(f->vnode, f);
}

const struct file_ops vnode_file_ops = {
    .read = vf_read,
    .write = vf_write,
    .ioctl = vf_ioctl,
    .poll = vf_poll,
    .getdents = vf_getdents,
    .stat = vnode_file_stat,
    .truncate = vf_truncate,
    .fsync = vf_fsync,
    .close = vf_close,
};

/* Used when the open hook fails: nothing to undo */
static const struct file_ops dead_file_ops = {
    .stat = vnode_file_stat,
};

/* ---- path operations ---- */

/* Lexically normalized absolute form of path (relative to the working directory) */
static char *absolute_path(const char *path)
{
    char *out = kalloc(PATH_MAX), *cwd = NULL;
    int err = 0;

    if (out == NULL)
        return NULL;
    if (path[0] != '/') {
        cwd = kalloc(PATH_MAX);
        err = cwd == NULL || vfs_getcwd(cwd, PATH_MAX) < 0;
    }
    if (!err)
        err = path_resolve(cwd != NULL ? cwd : "/", path, out, PATH_MAX);
    kfree(cwd);
    if (err) {
        kfree(out);
        return NULL;
    }

    return out;
}

int vfs_open_vnode(struct vnode *vp, int flags, const char *path, struct file **out)
{
    struct file *f;
    char *abs = path != NULL ? absolute_path(path) : NULL;
    int err;

    f = file_alloc(&vnode_file_ops, flags, vp->mode, NULL, abs != NULL ? abs : path);
    kfree(abs);
    if (f == NULL)
        return -ENOMEM;
    f->vnode = vnode_get(vp);
    if (vp->ops->open != NULL) {
        err = vp->ops->open(vp, f);
        if (err) {
            f->ops = &dead_file_ops;
            file_put(f);
            return err;
        }
    }
    /* Only the status flags stay (the open hook may have looked at the others) */
    f->flags &= O_ACCMODE | O_APPEND | O_NONBLOCK | O_SYNC;
    *out = f;

    return 0;
}

static int is_dot_or_dotdot(const char *name)
{
    return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

/* What opening with these flags needs */
static int open_mask(int flags)
{
    int acc = flags & O_ACCMODE;

    return (acc != O_WRONLY ? R_OK : 0) | (acc != O_RDONLY || (flags & O_TRUNC) ? W_OK : 0);
}

int vfs_open_exec(const char *path, struct file **out)
{
    struct nameidata nd;
    int err = namei(path, NI_FOLLOW, &nd);

    if (err)
        return err;
    if (nd.vp == NULL || !S_ISREG(nd.vp->mode))
        err = -EACCES;
    else
        err = vfs_permission(nd.vp, X_OK);
    if (!err)
        err = vfs_open_vnode(nd.vp, O_RDONLY, path, out);
    nd_release(&nd);

    return err;
}

int vfs_open(const char *path, int flags, mode_t mode, struct file **out)
{
    struct nameidata nd;
    struct vnode *vp;
    int acc = flags & O_ACCMODE;
    int created = 0;
    int err;

    if (flags & O_CREAT) {
        err = namei(path, NI_PARENT | ((flags & (O_EXCL | O_NOFOLLOW)) ? 0 : NI_FOLLOW), &nd);
        if (err)
            return err;
        if (nd.file == NULL && nd.vp == NULL) {
            struct vnode *dir = nd.dir;

            if (nd.trailing_slash)
                err = -EISDIR;
            else if (rdonly(dir))
                err = -EROFS;
            else if (dir->ops->create == NULL)
                err = -EACCES;
            else if (dir->unlinked)
                err = -ENOENT;
            else
                err = may_add(dir);
            if (!err)
                err = dir->ops->create(dir, nd.last, S_IFREG | (mode & 07777), &nd.vp);
            if (err) {
                nd_release(&nd);
                return err;
            }
            created = 1;
            inotify_entry(dir, IN_CREATE, nd.last, 0, 0);
        } else if (flags & O_EXCL) {
            nd_release(&nd);
            return -EEXIST;
        }
    } else {
        err = namei(path, (flags & O_NOFOLLOW) ? 0 : NI_FOLLOW, &nd);
        if (err)
            return err;
    }

    if (nd.file != NULL) {
        /* /proc/<pid>/fd/<n> of a pipe: the same open file */
        *out = file_get(nd.file);
        nd_release(&nd);
        return 0;
    }
    vp = nd.vp;
    if (S_ISLNK(vp->mode))
        err = -ELOOP;
    else if (S_ISSOCK(vp->mode))
        err = -ENXIO;
    else if ((flags & O_DIRECTORY) && !S_ISDIR(vp->mode))
        err = -ENOTDIR;
    else if (S_ISDIR(vp->mode) && (acc != O_RDONLY || (flags & (O_TRUNC | O_CREAT))))
        err = -EISDIR;
    else if (!created && (acc != O_RDONLY || (flags & O_TRUNC)) && S_ISREG(vp->mode) && rdonly(vp))
        err = -EROFS;
    else if (!created && (acc != O_RDONLY || (flags & O_TRUNC)) && vmobj_is_text(vp))
        err = -ETXTBSY;
    /* A new file can be written whatever its mode is */
    else if (!created)
        err = vfs_permission(vp, open_mask(flags));
    if (!err && !created && (flags & O_TRUNC) && S_ISREG(vp->mode) && vp->ops->truncate != NULL) {
        drop_setid(vp);
        err = vnode_truncate(vp, 0);
        if (!err)
            inotify_vnode(vp, IN_MODIFY, path);
    }
    if (!err)
        err = vfs_open_vnode(vp, flags, path, out);
    if (!err)
        inotify_vnode(vp, IN_OPEN, path);
    nd_release(&nd);

    return err;
}

int vfs_stat(const char *path, struct stat *st, int follow)
{
    struct nameidata nd;
    int err = namei(path, follow ? NI_FOLLOW : 0, &nd);

    if (err)
        return err;
    if (nd.file != NULL)
        err = nd.file->ops->stat(nd.file, st);
    else
        err = vfs_getattr(nd.vp, st);
    nd_release(&nd);

    return err;
}

int vfs_access(const char *path, int mode)
{
    struct cred *c = &current->cred;
    uid_t euid = c->euid;
    gid_t egid = c->egid;
    struct nameidata nd;
    int err;

    /* Nothing here sleeps, so nobody else sees the borrowed identity */
    c->euid = c->uid;
    c->egid = c->gid;
    err = namei(path, NI_FOLLOW, &nd);
    if (!err) {
        if (nd.vp != NULL) {
            if ((mode & W_OK) && S_ISREG(nd.vp->mode) && rdonly(nd.vp))
                err = -EROFS;
            else if (mode != F_OK)
                err = vfs_permission(nd.vp, mode);
        }
        nd_release(&nd);
    }
    c->euid = euid;
    c->egid = egid;

    return err;
}

/* Common start of unlink/rmdir/mkdir...: parent lookup, nd->vp may be NULL */
static int lookup_parent(const char *path, struct nameidata *nd)
{
    int err = namei(path, NI_PARENT, nd);

    if (err)
        return err;
    if (nd->file != NULL) {
        nd_release(nd);
        return -EPERM;
    }

    return 0;
}

int vfs_unlink(const char *path)
{
    struct nameidata nd;
    int err = lookup_parent(path, &nd);

    if (err)
        return err;
    if (nd.vp == NULL)
        err = -ENOENT;
    else if (nd.last[0] == '\0' || is_dot_or_dotdot(nd.last) || S_ISDIR(nd.vp->mode))
        err = -EISDIR;
    else if (rdonly(nd.dir))
        err = -EROFS;
    else if (nd.dir->ops->unlink == NULL)
        err = -EPERM;
    else
        err = may_remove(nd.dir, nd.vp);
    if (!err)
        err = nd.dir->ops->unlink(nd.dir, nd.last, nd.vp);
    if (!err) {
        inotify_entry(nd.dir, IN_DELETE, nd.last, 0, 0);
        inotify_unlinked(nd.vp);
    }
    nd_release(&nd);

    return err;
}

int vfs_mkdir(const char *path, mode_t mode)
{
    struct nameidata nd;
    int err = lookup_parent(path, &nd);

    if (err)
        return err;
    if (nd.vp != NULL)
        err = -EEXIST;
    else if (rdonly(nd.dir))
        err = -EROFS;
    else if (nd.dir->ops->mkdir == NULL)
        err = -EPERM;
    else if (nd.dir->unlinked)
        err = -ENOENT;
    else
        err = may_add(nd.dir);
    if (!err)
        err = nd.dir->ops->mkdir(nd.dir, nd.last, mode & 07777);
    if (!err)
        inotify_entry(nd.dir, IN_CREATE, nd.last, 1, 0);
    nd_release(&nd);

    return err;
}

int vfs_create_socket(const char *path, mode_t mode, struct vnode **out)
{
    struct nameidata nd;
    int err = lookup_parent(path, &nd);

    if (err)
        return err;
    if (nd.vp != NULL)
        err = -EEXIST;
    else if (rdonly(nd.dir))
        err = -EROFS;
    else if (nd.dir->ops->mksock == NULL)
        err = -EPERM;
    else if (nd.trailing_slash || nd.dir->unlinked)
        err = -ENOENT;
    else
        err = may_add(nd.dir);
    if (!err)
        err = nd.dir->ops->mksock(nd.dir, nd.last, mode & 07777, out);
    if (!err)
        inotify_entry(nd.dir, IN_CREATE, nd.last, 0, 0);
    nd_release(&nd);

    return err;
}

int vfs_lookup_socket(const char *path, struct vnode **out)
{
    struct nameidata nd;
    int err = namei(path, NI_FOLLOW, &nd);

    if (err)
        return err;
    if (nd.vp == NULL || !S_ISSOCK(nd.vp->mode))
        err = -ECONNREFUSED;
    else
        err = vfs_permission(nd.vp, W_OK);
    if (!err)
        *out = vnode_get(nd.vp);
    nd_release(&nd);

    return err;
}

/* Whether vp is the working directory of a live process */
static int vnode_is_cwd(struct vnode *vp)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->cwd == vp && p->state != PROC_ZOMBIE && p->state != PROC_DEAD)
            return 1;

    return 0;
}

int vfs_rmdir(const char *path)
{
    struct nameidata nd;
    int err = lookup_parent(path, &nd);

    if (err)
        return err;
    if (nd.vp == NULL)
        err = -ENOENT;
    else if (nd.last[0] == '\0')
        err = -EBUSY;
    else if (!strcmp(nd.last, "."))
        err = -EINVAL;
    else if (!strcmp(nd.last, ".."))
        err = -ENOTEMPTY;
    else if (!S_ISDIR(nd.vp->mode))
        err = -ENOTDIR;
    else if (nd.vp == nd.vp->mnt->root || vnode_is_cwd(nd.vp))
        err = -EBUSY;
    else if (rdonly(nd.dir))
        err = -EROFS;
    else if (nd.dir->ops->rmdir == NULL)
        err = -EPERM;
    else
        err = may_remove(nd.dir, nd.vp);
    if (!err)
        err = nd.dir->ops->rmdir(nd.dir, nd.last, nd.vp);
    if (!err) {
        inotify_entry(nd.dir, IN_DELETE, nd.last, 1, 0);
        inotify_unlinked(nd.vp);
    }
    nd_release(&nd);

    return err;
}

/* Whether dir is vp or below it (same filesystem) */
static int vnode_is_ancestor(struct vnode *vp, struct vnode *dir)
{
    struct vnode *cur = vnode_get(dir), *parent;
    int found = 0;

    for (;;) {
        if (cur == vp) {
            found = 1;
            break;
        }
        if (cur == cur->mnt->root || vfs_lookup(cur, "..", &parent))
            break;
        vnode_put(cur);
        cur = parent;
    }
    vnode_put(cur);

    return found;
}

int vfs_rename(const char *from, const char *to)
{
    struct nameidata o, n;
    struct vnode *vp, *target;
    int err, same = 0;

    err = lookup_parent(from, &o);
    if (err)
        return err;
    err = lookup_parent(to, &n);
    if (err) {
        nd_release(&o);
        return err;
    }
    vp = o.vp;
    target = n.vp;
    if (vp == NULL)
        err = -ENOENT;
    else if (o.last[0] == '\0' || n.last[0] == '\0')
        err = -EBUSY;
    else if (is_dot_or_dotdot(o.last) || is_dot_or_dotdot(n.last))
        err = -EINVAL;
    else if (vp == vp->mnt->root || (target != NULL && target == target->mnt->root))
        err = -EBUSY;
    else if (o.dir->mnt != n.dir->mnt || vp->mnt != o.dir->mnt)
        err = -EXDEV;
    else if (rdonly(o.dir))
        err = -EROFS;
    else if (n.trailing_slash && !S_ISDIR(vp->mode))
        err = -ENOTDIR;
    else if (o.dir->ops->rename == NULL)
        err = -EPERM;
    else if (n.dir->unlinked)
        err = -ENOENT;
    else if (target == vp && o.dir != n.dir)
        same = 1;   /* two links to the same file: nothing to do */
    else if (target == vp && !strcmp(o.last, n.last))
        same = 1;
    else if (target != NULL && target != vp && S_ISDIR(vp->mode) && !S_ISDIR(target->mode))
        err = -ENOTDIR;
    else if (target != NULL && target != vp && !S_ISDIR(vp->mode) && S_ISDIR(target->mode))
        err = -EISDIR;
    else if (S_ISDIR(vp->mode) && o.dir != n.dir && vnode_is_ancestor(vp, n.dir))
        err = -EINVAL;
    if (!err && !same) {
        err = may_remove(o.dir, vp);
        if (!err)
            err = target != NULL ? may_remove(n.dir, target) : may_add(n.dir);
        /* ".." of a directory that moves is a change to the directory */
        if (!err && S_ISDIR(vp->mode) && o.dir != n.dir)
            err = vfs_permission(vp, W_OK);
    }
    if (!err && !same)
        err = o.dir->ops->rename(o.dir, o.last, vp, n.dir, n.last, target);
    if (!err && !same) {
        uint32_t cookie = inotify_cookie();

        inotify_entry(o.dir, IN_MOVED_FROM, o.last, S_ISDIR(vp->mode), cookie);
        inotify_entry(n.dir, IN_MOVED_TO, n.last, S_ISDIR(vp->mode), cookie);
        inotify_vnode(vp, IN_MOVE_SELF, NULL);
        if (target != NULL && target != vp)
            inotify_unlinked(target);
    }
    nd_release(&o);
    nd_release(&n);

    return err;
}

int vfs_truncate(const char *path, off_t length)
{
    struct nameidata nd;
    struct vnode *vp;
    int err;

    if (length < 0)
        return -EINVAL;
    err = namei(path, NI_FOLLOW, &nd);
    if (err)
        return err;
    vp = nd.vp;
    if (vp == NULL)
        err = -EINVAL;
    else if (S_ISDIR(vp->mode))
        err = -EISDIR;
    else if (!S_ISREG(vp->mode) || vp->ops->truncate == NULL)
        err = -EINVAL;
    else if (rdonly(vp))
        err = -EROFS;
    else if (vmobj_is_text(vp))
        err = -ETXTBSY;
    else
        err = vfs_permission(vp, W_OK);
    if (!err) {
        drop_setid(vp);
        err = vnode_truncate(vp, length);
        if (!err)
            inotify_vnode(vp, IN_MODIFY, path);
    }
    nd_release(&nd);

    return err;
}

int vfs_link(const char *from, const char *to)
{
    struct nameidata o, n;
    int err = namei(from, 0, &o);

    if (err)
        return err;
    if (o.file != NULL) {
        nd_release(&o);
        return -EXDEV;
    }
    err = lookup_parent(to, &n);
    if (err) {
        nd_release(&o);
        return err;
    }
    if (S_ISDIR(o.vp->mode))
        err = -EPERM;
    else if (n.vp != NULL)
        err = -EEXIST;
    else if (n.dir->mnt != o.vp->mnt)
        err = -EXDEV;
    else if (rdonly(n.dir))
        err = -EROFS;
    else if (n.dir->ops->link == NULL)
        err = -EPERM;
    /* A link would keep alive a file, perhaps a set-id program, that its owner deletes */
    else if (!is_owner(o.vp) && (!S_ISREG(o.vp->mode) || (o.vp->mode & (S_ISUID | S_ISGID)) ||
                                 vfs_permission(o.vp, R_OK | W_OK)))
        err = -EPERM;
    else
        err = may_add(n.dir);
    if (!err)
        err = n.dir->ops->link(n.dir, n.last, o.vp);
    if (!err) {
        inotify_entry(n.dir, IN_CREATE, n.last, 0, 0);
        inotify_vnode(o.vp, IN_ATTRIB, NULL);
    }
    nd_release(&o);
    nd_release(&n);

    return err;
}

int vfs_symlink(const char *target, const char *path)
{
    struct nameidata nd;
    int err;

    if (target[0] == '\0')
        return -ENOENT;
    err = lookup_parent(path, &nd);
    if (err)
        return err;
    if (nd.vp != NULL)
        err = -EEXIST;
    else if (rdonly(nd.dir))
        err = -EROFS;
    else if (nd.dir->ops->symlink == NULL)
        err = -EPERM;
    else
        err = may_add(nd.dir);
    if (!err)
        err = nd.dir->ops->symlink(nd.dir, nd.last, target);
    if (!err)
        inotify_entry(nd.dir, IN_CREATE, nd.last, 0, 0);
    nd_release(&nd);

    return err;
}

int vfs_readlink(const char *path, char *buf, size_t size)
{
    struct nameidata nd;
    int err = namei(path, 0, &nd);

    if (err)
        return err;
    if (nd.vp == NULL || !S_ISLNK(nd.vp->mode) || nd.vp->ops->readlink == NULL)
        err = -EINVAL;
    else
        err = nd.vp->ops->readlink(nd.vp, buf, size);
    nd_release(&nd);

    return err;
}

int vfs_setattr(const char *path, const struct vattr *va, int follow)
{
    struct nameidata nd;
    int err = namei(path, follow ? NI_FOLLOW : 0, &nd);

    if (err)
        return err;
    if (nd.vp == NULL)
        err = 0;    /* pipe reached through /proc: nothing to store */
    else
        err = vfs_fsetattr(nd.vp, va);
    if (!err && nd.vp != NULL)
        inotify_vnode(nd.vp, IN_ATTRIB, path);
    nd_release(&nd);

    return err;
}

int vfs_watch(struct file *instance, const char *path, uint32_t mask)
{
    struct nameidata nd;
    int err = namei(path, (mask & IN_DONT_FOLLOW) ? 0 : NI_FOLLOW, &nd);

    if (err)
        return err;
    if (nd.vp == NULL)
        err = -EINVAL;
    else
        err = vfs_permission(nd.vp, R_OK);
    if (!err)
        err = inotify_watch_vnode(instance, nd.vp, mask);
    nd_release(&nd);

    return err;
}

static int set_cwd(struct vnode *vp)
{
    int err = S_ISDIR(vp->mode) ? vfs_permission(vp, X_OK) : -ENOTDIR;

    if (err)
        return err;
    if (current->cwd != NULL)
        vnode_put(current->cwd);
    current->cwd = vnode_get(vp);

    return 0;
}

int vfs_chdir(const char *path)
{
    struct nameidata nd;
    int err = namei(path, NI_FOLLOW, &nd);

    if (err)
        return err;
    err = nd.vp != NULL ? set_cwd(nd.vp) : -ENOTDIR;
    nd_release(&nd);

    return err;
}

int vfs_fchdir(struct file *f)
{
    return f->vnode != NULL ? set_cwd(f->vnode) : -ENOTDIR;
}

struct find_ino_ctx {
    uint32_t ino;
    char *name;
    int found;
};

static int find_ino_fill(void *ctx, const char *name, uint32_t ino, unsigned char type, off_t next)
{
    struct find_ino_ctx *c = ctx;

    (void) type;
    (void) next;
    if (ino != c->ino || c->found)
        return 0;
    strncpy(c->name, name, NAME_MAX);
    c->name[NAME_MAX] = '\0';
    c->found = 1;

    return 1;
}

int vfs_path_of(struct vnode *vp, char *buf, size_t size)
{
    char *path, *name;
    size_t start = PATH_MAX - 1;
    struct vnode *cur, *parent;
    int err = 0;

    if (!S_ISDIR(vp->mode))
        return -ENOTDIR;
    path = kalloc(PATH_MAX);
    name = kalloc(NAME_MAX + 1);
    if (path == NULL || name == NULL) {
        kfree(path);
        kfree(name);
        return -ENOMEM;
    }
    path[start] = '\0';
    cur = vnode_get(vp);
    for (;;) {
        struct find_ino_ctx ctx = { 0, name, 0 };
        off_t pos = 2;
        size_t len;

        /* Mount roots stand for the directory they cover */
        while (cur == cur->mnt->root && cur->mnt->covered != NULL) {
            struct vnode *covered = vnode_get(cur->mnt->covered);

            vnode_put(cur);
            cur = covered;
        }
        if (cur == cur->mnt->root)
            break;
        if (cur->unlinked) {
            err = -ENOENT;
            break;
        }
        err = vfs_lookup(cur, "..", &parent);
        if (err)
            break;
        ctx.ino = cur->ino;
        if (parent->ops->readdir != NULL)
            err = parent->ops->readdir(parent, &pos, find_ino_fill, &ctx);
        vnode_put(cur);
        cur = parent;
        if (!err && !ctx.found)
            err = -ENOENT;
        if (err)
            break;
        len = strlen(name);
        if (len + 1 > start) {
            err = -ENAMETOOLONG;
            break;
        }
        start -= len;
        memcpy(path + start, name, len);
        path[--start] = '/';
    }
    vnode_put(cur);
    if (!err) {
        if (path[start] == '\0')
            path[--start] = '/';
        if (PATH_MAX - start > size)
            err = -ERANGE;
        else
            memcpy(buf, path + start, PATH_MAX - start);
    }
    kfree(path);
    kfree(name);

    return err ? err : (int) (PATH_MAX - start);
}

int vfs_getcwd(char *buf, size_t size)
{
    struct vnode *cwd = vfs_cwd(current);
    int len = vfs_path_of(cwd, buf, size);

    vnode_put(cwd);

    return len;
}

int vfs_statvfs(const char *path, struct statvfs *st)
{
    struct nameidata nd;
    int err = namei(path, NI_FOLLOW, &nd);

    if (err)
        return err;
    err = nd.vp != NULL ? vfs_vstatvfs(nd.vp, st) : -ENOSYS;
    nd_release(&nd);

    return err;
}

/* ---- mounts ---- */

static const struct fs_type *fs_type_find(const char *name)
{
    if (!strcmp(name, "vfat") || !strcmp(name, "fat"))
        name = "fat32";
    else if (!strcmp(name, "proc"))
        name = "procfs";
    for (size_t i = 0; i < ARR_SIZE(fs_types); i++)
        if (!strcmp(fs_types[i]->name, name))
            return fs_types[i];

    return NULL;
}

/* Mounts a filesystem on covered (referenced by the mount from now on), NULL for "/" */
static int do_mount(const struct fs_type *type, const char *source, struct vnode *covered,
                    int flags, const void *data)
{
    struct mount *m = kcalloc(1, sizeof(*m)), **tail;
    int err;

    if (m == NULL)
        return -ENOMEM;
    m->type = type;
    m->flags = flags & (MS_RDONLY | MS_NOSUID);
    m->dev = next_anon_dev++;
    strncpy(m->source, source != NULL ? source : "none", sizeof(m->source) - 1);
    err = type->mount(m, m->source, data);
    if (err) {
        kfree(m);
        return err;
    }
    if (covered != NULL) {
        m->covered = vnode_get(covered);
        covered->mounted = m;
    } else {
        root_mount = m;
    }
    for (tail = &mount_list; *tail != NULL; tail = &(*tail)->next)
        ;
    *tail = m;

    return 0;
}

int vfs_mount(const char *source, const char *target, const char *fstype, int flags, const void *data)
{
    const struct fs_type *type = fs_type_find(fstype);
    struct nameidata nd;
    int err;

    if (type == NULL)
        return -ENODEV;
    err = namei(target, NI_FOLLOW, &nd);
    if (err)
        return err;
    if (nd.vp == NULL || !S_ISDIR(nd.vp->mode))
        err = -ENOTDIR;
    else if (nd.vp == nd.vp->mnt->root)
        err = -EBUSY;
    else
        err = do_mount(type, source, nd.vp, flags, data);
    nd_release(&nd);

    return err;
}

int vfs_umount(const char *target)
{
    struct nameidata nd;
    struct mount *m, **link;
    int err = namei(target, NI_FOLLOW, &nd);

    if (err)
        return err;
    m = nd.vp != NULL ? nd.vp->mnt : NULL;
    if (m == NULL || nd.vp != m->root) {
        nd_release(&nd);
        return -EINVAL;
    }
    nd_release(&nd);
    if (m == root_mount)
        return -EBUSY;
    /* Busy while anything but the mount itself holds a vnode of it */
    for (struct vnode *vp = vall; vp != NULL; vp = vp->all_next)
        if (vp->mnt == m && vp->refcount > inotify_refs(vp) + (vp == m->root))
            return -EBUSY;
    for (struct mount *sub = mount_list; sub != NULL; sub = sub->next)
        if (sub->covered != NULL && sub->covered->mnt == m)
            return -EBUSY;

    inotify_unmount(m);
    if (m->ops != NULL && m->ops->sync != NULL)
        m->ops->sync(m);
    vnode_put(m->root);
    m->covered->mounted = NULL;
    vnode_put(m->covered);
    for (link = &mount_list; *link != NULL; link = &(*link)->next) {
        if (*link == m) {
            *link = m->next;
            break;
        }
    }
    if (m->ops != NULL && m->ops->unmount != NULL)
        m->ops->unmount(m);
    kfree(m);

    return 0;
}

void vfs_sync(void)
{
    for (struct vnode *vp = vall; vp != NULL; vp = vp->all_next)
        vmobj_flush(vp);
    for (struct mount *m = mount_list; m != NULL; m = m->next)
        if (m->ops != NULL && m->ops->sync != NULL)
            m->ops->sync(m);
}

void vfs_shutdown(void)
{
    vfs_sync();
    for (struct mount *m = mount_list; m != NULL; m = m->next)
        if (m->ops != NULL && m->ops->shutdown != NULL)
            m->ops->shutdown(m);
}

/* Mounts type on the root directory name, creating it if needed */
static void mount_boot(const char *path, const struct fs_type *type, int flags)
{
    struct nameidata nd;
    int err = namei(path, NI_FOLLOW, &nd);

    if (err == -ENOENT) {
        err = vfs_mkdir(path, 0755);
        if (!err)
            err = namei(path, NI_FOLLOW, &nd);
    }
    if (!err) {
        err = nd.vp != NULL ? do_mount(type, "none", nd.vp, flags, NULL) : -ENOTDIR;
        nd_release(&nd);
    }
    if (err)
        printk("vfs: can't mount %s on %s (error %d)\n", type->name, path, -err);
}

int vfs_init(void)
{
    static const struct vattr run_attr = { .mask = VA_MODE, .mode = 0755 };
    static const struct vattr shm_attr = { .mask = VA_MODE, .mode = 01777 };
    struct blk_device *root;
    char source[32];
    int err;

    blk_init();
    root = blk_root_partition();
    if (root == NULL)
        return -ENODEV;
    ksnprintf(source, sizeof(source), "/dev/%s", root->name);
    err = do_mount(root->type == BLK_LINUX_TYPE ? &ext2_fs_type : &fat32_fs_type, source, NULL, 0, NULL);
    if (err)
        return err;
    mount_boot("/dev", &devfs_fs_type, 0);
    mount_boot("/proc", &procfs_fs_type, 0);
    mount_boot("/tmp", &tmpfs_fs_type, MS_NOSUID);
    /* State of running programs, which only root makes */
    mount_boot("/run", &tmpfs_fs_type, MS_NOSUID);
    vfs_setattr("/run", &run_attr, 1);
    /* Shared memory with a name (shm_open) */
    vfs_mkdir("/run/shm", 0777);
    vfs_setattr("/run/shm", &shm_attr, 1);

    return 0;
}

/* ---- process hooks ---- */

void vfs_proc_fork(struct process *child, struct process *parent)
{
    child->cwd = parent->cwd != NULL ? vnode_get(parent->cwd) : NULL;
    child->ctty = parent->ctty;
}

void vfs_proc_exit(struct process *p)
{
    if (p->cwd != NULL)
        vnode_put(p->cwd);
    p->cwd = NULL;
    if (p->ctty != NULL && p->pid == p->sid)
        tty_session_exit(p->ctty, p->sid);
    p->ctty = NULL;
}

int dirent_emit(void *buf, size_t size, size_t *used, uint32_t ino, uint32_t off,
                unsigned char type, const char *name)
{
    size_t name_len = strlen(name);
    size_t reclen = ALIGN_UP(__builtin_offsetof(struct butos_dirent, d_name) + name_len + 1, 4);
    struct butos_dirent *d;

    if (*used + reclen > size)
        return -1;
    d = (struct butos_dirent *) ((uint8_t *) buf + *used);
    memset(d, 0, reclen);
    d->d_ino = ino;
    d->d_off = (__b_off_t) off;
    d->d_reclen = (unsigned short) reclen;
    d->d_type = type;
    memcpy(d->d_name, name, name_len + 1);
    *used += reclen;

    return 0;
}
