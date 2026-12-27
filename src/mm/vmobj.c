#include <mm/vmobj.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <mm/kheap.h>
#include <fs/vfs.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/mman.h>

#define FRAME(f)    ((f) & ~(uintptr_t) (PAGE_SIZE - 1))

struct vmobj *vmobj_get(struct vnode *vp)
{
    struct vmobj *obj;

    if (vp != NULL && vp->obj != NULL)
        return vp->obj;
    obj = kcalloc(1, sizeof(*obj));
    if (obj != NULL && vp != NULL) {
        obj->vnode = vnode_get(vp);
        vp->obj = obj;
    }

    return obj;
}

void vmobj_attach(struct vmobj *obj, struct vma *v)
{
    v->obj = obj;
    v->obj_next = obj->maps;
    obj->maps = v;
    obj->ntext += v->text;
}

int vmobj_is_text(struct vnode *vp)
{
    return vp->obj != NULL && vp->obj->ntext > 0;
}

static void vmobj_free(struct vmobj *obj)
{
    struct vnode *vp = obj->vnode;

    /* If nobody else has the file and it has no name, nobody will ever read it */
    if (vp != NULL && !(vp->unlinked && vp->refcount == 1) && vmobj_flush(vp) > 0 &&
        vp->mnt->ops != NULL && vp->mnt->ops->sync != NULL)
        vp->mnt->ops->sync(vp->mnt);
    for (uint32_t i = 0; i < obj->nframes; i++)
        if (obj->frames[i])
            pmm_free(FRAME(obj->frames[i]));
    kfree(obj->frames);
    kfree(obj);
    if (vp != NULL) {
        vp->obj = NULL;
        vnode_put(vp);
    }
}

void vmobj_detach(struct vma *v)
{
    struct vmobj *obj = v->obj;
    struct vma **link;

    if (obj == NULL)
        return;
    for (link = &obj->maps; *link != v; link = &(*link)->obj_next)
        ;
    *link = v->obj_next;
    v->obj = NULL;
    obj->ntext -= v->text;
    if (obj->maps == NULL)
        vmobj_free(obj);
}

static int file_size(struct vnode *vp, uint32_t *size)
{
    struct stat st;
    int err = vfs_getattr(vp, &st);

    *size = err ? 0 : (uint32_t) st.st_size;

    return err;
}

/* Reads a page of the file, zeros after its end */
static int load_page(struct vnode *vp, uint32_t index, uintptr_t frame)
{
    uint32_t size;
    ssize_t r;
    int err = file_size(vp, &size);

    if (err)
        return err;
    if (index >= ALIGN_UP(size, PAGE_SIZE) / PAGE_SIZE)
        return -EFAULT;
    r = vp->ops->read(vp, NULL, phys_to_virt(frame), PAGE_SIZE, (off_t) (index * PAGE_SIZE));

    return r < 0 ? (int) r : 0;
}

static int frames_reserve(struct vmobj *obj, uint32_t n)
{
    uint32_t cap = MAX(MAX(n, obj->nframes * 2), 16u);
    uintptr_t *p;

    if (n <= obj->nframes)
        return 0;
    p = krealloc(obj->frames, cap * sizeof(*p));
    if (p == NULL)
        return -ENOMEM;
    memset(p + obj->nframes, 0, (cap - obj->nframes) * sizeof(*p));
    obj->frames = p;
    obj->nframes = cap;

    return 0;
}

int vmobj_page(struct vmobj *obj, uint32_t index, uintptr_t *frame)
{
    struct vnode *vp = obj->vnode;
    uintptr_t new;
    int err;

    if (vp != NULL && vp->ops->getpage != NULL)
        return vp->ops->getpage(vp, index, frame);
    if (index >= obj->nframes || obj->frames[index] == 0) {
        new = pmm_alloc_zero();
        if (new == 0)
            return -ENOMEM;
        err = vp != NULL ? load_page(vp, index, new) : 0;
        if (!err)
            err = frames_reserve(obj, index + 1);
        if (err) {
            pmm_free(new);
            return err;
        }
        obj->frames[index] = new;
    }
    *frame = FRAME(obj->frames[index]);

    return 0;
}

void vmobj_mark_dirty(struct vmobj *obj, uint32_t index)
{
    if (index < obj->nframes && obj->frames[index])
        obj->frames[index] |= VMOBJ_DIRTY;
}

/* Returns how many pages were written, or -errno */
int vmobj_flush(struct vnode *vp)
{
    struct vmobj *obj = vp->obj;
    uint32_t size;
    int err, written = 0;

    if (obj == NULL || obj->nframes == 0)
        return 0;
    for (struct vma *v = obj->maps; v != NULL; v = v->obj_next)
        if (v->shared && (v->maxprot & PROT_WRITE))
            mm_collect_dirty(v);
    err = file_size(vp, &size);
    if (err)
        return err;
    for (uint32_t i = 0; i < obj->nframes && i * PAGE_SIZE < size; i++) {
        uint32_t off = i * PAGE_SIZE;
        ssize_t r;

        if (!(obj->frames[i] & VMOBJ_DIRTY))
            continue;
        r = vp->ops->write(vp, NULL, phys_to_virt(FRAME(obj->frames[i])), MIN(PAGE_SIZE, size - off), (off_t) off);
        if (r < 0)
            return (int) r;
        obj->frames[i] &= ~VMOBJ_DIRTY;
        written++;
    }

    return written;
}

void vmobj_written(struct vnode *vp, uint32_t off, const void *buf, size_t n)
{
    struct vmobj *obj = vp->obj;
    const uint8_t *in = buf;

    if (obj == NULL)
        return;
    while (n > 0) {
        uint32_t index = off / PAGE_SIZE, at = off % PAGE_SIZE;
        size_t chunk = MIN(n, (size_t) (PAGE_SIZE - at));

        if (index >= obj->nframes)
            break;
        if (obj->frames[index])
            memcpy((uint8_t *) phys_to_virt(FRAME(obj->frames[index])) + at, in, chunk);
        off += chunk;
        in += chunk;
        n -= chunk;
    }
}

void vmobj_truncated(struct vnode *vp, uint32_t size)
{
    struct vmobj *obj = vp->obj;
    uint32_t first = ALIGN_UP(size, PAGE_SIZE) / PAGE_SIZE;

    if (obj == NULL)
        return;
    /* Also the private copies: the next access gets a SIGBUS */
    for (struct vma *v = obj->maps; v != NULL; v = v->obj_next) {
        uint32_t pages = (v->end - v->start) / PAGE_SIZE;

        if (first < v->pgoff + pages)
            mm_unmap(v, first > v->pgoff ? v->start + (first - v->pgoff) * PAGE_SIZE : v->start, v->end);
    }
    for (uint32_t i = first; i < obj->nframes; i++) {
        if (obj->frames[i])
            pmm_free(FRAME(obj->frames[i]));
        obj->frames[i] = 0;
    }
    if (size % PAGE_SIZE && first <= obj->nframes && obj->frames[first - 1])
        memset((uint8_t *) phys_to_virt(FRAME(obj->frames[first - 1])) + size % PAGE_SIZE, 0,
               PAGE_SIZE - size % PAGE_SIZE);
}
