#ifndef MM_VMOBJ_H
#define MM_VMOBJ_H

#include <include/def.h>

/*
 * What a region maps when it isn't private zeroed memory: the pages of a
 * file, or memory shared with the children (MAP_SHARED | MAP_ANONYMOUS).
 *
 * A file has at most one object (vnode->obj), so all its mappings see the
 * same frames. It exists as long as something maps the file. A filesystem in
 * RAM lends its own frames (vnode_ops.getpage); for the others the object
 * reads pages at the first fault, keeps them current when the file is written
 * or truncated, and writes the ones changed through a shared mapping back:
 * when the file is read, at msync, fsync, sync and when the last region goes.
 */

struct vnode;
struct vma;

struct vmobj {
    struct vnode *vnode;    /* referenced, NULL for anonymous memory */
    struct vma *maps;       /* regions, linked through obj_next */
    uintptr_t *frames;      /* by page number, 0: not there; VMOBJ_DIRTY may be set */
    uint32_t nframes;
    int ntext;              /* regions that are programs running */
};

#define VMOBJ_DIRTY     1u

/* Object of a file, or new anonymous memory if vp is NULL. It has to be attached at once */
struct vmobj *vmobj_get(struct vnode *vp);
/* v becomes a region of obj / leaves it; without regions the object goes */
void vmobj_attach(struct vmobj *obj, struct vma *v);
void vmobj_detach(struct vma *v);
/* Frame of a page (no reference added): -EFAULT past the end of the file, -ENOMEM, -EIO... */
int vmobj_page(struct vmobj *obj, uint32_t index, uintptr_t *frame);
void vmobj_mark_dirty(struct vmobj *obj, uint32_t index);

/* Whether vp is a program that is running: it can't be written */
int vmobj_is_text(struct vnode *vp);

/* For the VFS, vp may have no object. Writes the changed pages back */
int vmobj_flush(struct vnode *vp);
/* write() has put n bytes in the file at off */
void vmobj_written(struct vnode *vp, uint32_t off, const void *buf, size_t n);
/* The file now ends at size (or was extended and ended there): what is past it goes */
void vmobj_truncated(struct vnode *vp, uint32_t size);

#endif
