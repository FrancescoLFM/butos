#ifndef FS_NAMEI_H
#define FS_NAMEI_H

#include <fs/vfs.h>

/*
 * Path walk: components are looked up one at a time starting from the root
 * or the working directory, "." and ".." are resolved physically (".." of
 * a mount root goes to the parent of the mount point, ".." of "/" is "/"),
 * mount points are crossed, symbolic links are followed (at most
 * SYMLOOP_MAX of them per walk, then -ELOOP). A trailing slash requires a
 * directory. Errors: -ENOENT, -ENOTDIR, -ENAMETOOLONG (component longer than
 * NAME_MAX), -ELOOP.
 */

#define SYMLOOP_MAX     16

/* Follow a symbolic link in the last component */
#define NI_FOLLOW       1
/* Stop at the parent of the last component: nd->dir and nd->last are set,
   nd->vp is the last component (not followed unless NI_FOLLOW) or NULL if it
   doesn't exist. "/" gives dir = vp = root and last = "". */
#define NI_PARENT       2

struct nameidata {
    struct vnode *dir;          /* NI_PARENT: parent directory, referenced */
    struct vnode *vp;           /* result, referenced (NULL: missing last component) */
    struct file *file;          /* magic link to an open object without a vnode (pipe) */
    char last[NAME_MAX + 1];
    int trailing_slash;
};

int namei(const char *path, int flags, struct nameidata *nd);
/* Drops the references held by nd */
void nd_release(struct nameidata *nd);
/* One lookup step in dir (which must be a directory): handles ".", ".." and mounts */
int vfs_lookup(struct vnode *dir, const char *name, struct vnode **out);

#endif
