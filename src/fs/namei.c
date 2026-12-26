#include <fs/namei.h>
#include <proc/proc.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/fcntl.h>

int vfs_lookup(struct vnode *dir, const char *name, struct vnode **out)
{
    struct vnode *vp;
    int err;

    if (!S_ISDIR(dir->mode))
        return -ENOTDIR;
    if (name[0] == '.' && name[1] == '\0') {
        *out = vnode_get(dir);
        return 0;
    }
    if (name[0] == '.' && name[1] == '.' && name[2] == '\0') {
        /* Up through the mount points this directory is the root of */
        while (dir == dir->mnt->root && dir->mnt->covered != NULL)
            dir = dir->mnt->covered;
        if (dir == dir->mnt->root) {
            *out = vnode_get(dir);
            return 0;
        }
    }
    if (dir->ops->lookup == NULL)
        return -ENOTDIR;
    err = dir->ops->lookup(dir, name, &vp);
    if (err)
        return err;
    /* Down into whatever is mounted here */
    while (vp->mounted != NULL) {
        struct vnode *root = vnode_get(vp->mounted->root);

        vnode_put(vp);
        vp = root;
    }
    *out = vp;

    return 0;
}

/* Builds link text + rest in buf (rest may point inside buf) */
static int splice_link(struct vnode *link, char *buf, const char *rest)
{
    char *target = kalloc(PATH_MAX);
    size_t rest_len = strlen(rest);
    int len;

    if (target == NULL)
        return -ENOMEM;
    len = link->ops->readlink != NULL ? link->ops->readlink(link, target, PATH_MAX) : -EINVAL;
    if (len >= 0 && len == 0)
        len = -ENOENT;
    if (len >= 0 && (size_t) len + rest_len + 1 > PATH_MAX)
        len = -ENAMETOOLONG;
    if (len < 0) {
        kfree(target);
        return len;
    }
    memmove(buf + len, rest, rest_len + 1);
    memcpy(buf, target, (size_t) len);
    kfree(target);

    return 0;
}

void nd_release(struct nameidata *nd)
{
    if (nd->dir != NULL)
        vnode_put(nd->dir);
    if (nd->vp != NULL)
        vnode_put(nd->vp);
    if (nd->file != NULL)
        file_put(nd->file);
    nd->dir = nd->vp = NULL;
    nd->file = NULL;
}

int namei(const char *path, int flags, struct nameidata *nd)
{
    struct vnode *dir, *vp = NULL;
    size_t path_len = strlen(path);
    int links = 0, err = 0;
    char *buf, *p;

    memset(nd, 0, sizeof(*nd));
    if (path_len == 0)
        return -ENOENT;
    if (path_len >= PATH_MAX)
        return -ENAMETOOLONG;
    buf = kalloc(PATH_MAX);
    if (buf == NULL)
        return -ENOMEM;
    memcpy(buf, path, path_len + 1);
    nd->trailing_slash = path[path_len - 1] == '/';

    dir = buf[0] == '/' ? vfs_root() : vfs_cwd(current);
    p = buf;
    for (;;) {
        const char *comp;
        size_t len;
        int last, trailing;
        char *rest;

        while (*p == '/')
            p++;
        if (*p == '\0') {
            /* "/" or a path ending in slashes after a symlink */
            if (flags & NI_PARENT) {
                nd->dir = dir;
                nd->vp = vnode_get(dir);
                nd->last[0] = '\0';
            } else {
                nd->vp = dir;
            }
            dir = NULL;
            break;
        }
        comp = p;
        while (*p && *p != '/')
            p++;
        len = (size_t) (p - comp);
        rest = p;
        trailing = *p == '/';
        while (*p == '/')
            p++;
        last = *p == '\0';
        if (len > NAME_MAX) {
            err = -ENAMETOOLONG;
            break;
        }
        memcpy(nd->last, comp, len);
        nd->last[len] = '\0';
        if (!S_ISDIR(dir->mode)) {
            err = -ENOTDIR;
            break;
        }

        err = vfs_permission(dir, X_OK);
        if (err)
            break;
        err = vfs_lookup(dir, nd->last, &vp);
        if (err) {
            if (err == -ENOENT && last && (flags & NI_PARENT)) {
                nd->dir = dir;
                dir = NULL;
                nd->vp = NULL;
                err = 0;
            }
            break;
        }

        if (vp->ops->follow != NULL && (!last || (flags & NI_FOLLOW) || trailing)) {
            struct vnode *target = NULL;
            struct file *file = NULL;

            err = vp->ops->follow(vp, &target, &file);
            vnode_put(vp);
            vp = NULL;
            if (err)
                break;
            if (file != NULL) {
                if (!last) {
                    file_put(file);
                    err = -ENOTDIR;
                    break;
                }
                nd->file = file;
                if (flags & NI_PARENT) {
                    nd->dir = dir;
                    dir = NULL;
                }
                break;
            }
            vp = target;
        } else if (S_ISLNK(vp->mode) && (!last || (flags & NI_FOLLOW) || trailing)) {
            if (++links > SYMLOOP_MAX) {
                err = -ELOOP;
                break;
            }
            /* In a directory like /tmp, a link of somebody else is likely a trap */
            if ((dir->mode & (S_ISVTX | S_IWOTH)) == (S_ISVTX | S_IWOTH) &&
                vp->uid != current->cred.euid && vp->uid != dir->uid) {
                err = -EACCES;
                break;
            }
            err = splice_link(vp, buf, rest);
            vnode_put(vp);
            vp = NULL;
            if (err)
                break;
            if (buf[0] == '/') {
                vnode_put(dir);
                dir = vfs_root();
            }
            p = buf;
            continue;
        }

        if (last) {
            if (flags & NI_PARENT) {
                nd->dir = dir;
                dir = NULL;
            }
            nd->vp = vp;
            vp = NULL;
            break;
        }
        vnode_put(dir);
        dir = vp;
        vp = NULL;
    }
    if (dir != NULL)
        vnode_put(dir);
    if (vp != NULL)
        vnode_put(vp);
    kfree(buf);
    if (err) {
        nd_release(nd);
        return err;
    }
    if (nd->trailing_slash && nd->vp != NULL && !S_ISDIR(nd->vp->mode)) {
        nd_release(nd);
        return -ENOTDIR;
    }

    return 0;
}
