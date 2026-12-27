/*
 * tmpfs: files and directories in RAM (mounted on /tmp, and wherever
 * mount -t tmpfs puts one). File data lives in 4 KiB frames (holes read as
 * zeros), directories are lists of entries, each with a sequence number
 * that serves as its readdir position (stable while entries come and go).
 * Hard links and symbolic links are supported. Everything is lost at
 * unmount / reboot.
 */

#include <fs/vfs.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/stat.h>

struct tmpfs_node;

struct tmpfs_dirent {
    struct tmpfs_dirent *next;
    uint32_t seq;
    struct tmpfs_node *node;
    char name[];
};

struct tmpfs_node {
    uint32_t ino;
    mode_t mode;
    uid_t uid;
    gid_t gid;
    int nlink;
    uint32_t atime, mtime, ctime;
    /* Directories */
    struct tmpfs_dirent *entries;
    uint32_t next_seq;
    struct tmpfs_node *parent;
    /* Regular files */
    uint8_t **pages;
    uint32_t npages;
    uint32_t size;
    /* Symbolic links */
    char *link;
};

struct tmpfs {
    uint32_t next_ino;
    size_t pages_used;
    size_t pages_max;
    struct tmpfs_node *root;
};

static const struct vnode_ops tmpfs_vnode_ops;

static struct tmpfs *fs_of(struct vnode *vp)
{
    return vp->mnt->priv;
}

static struct tmpfs_node *node_new(struct tmpfs *fs, mode_t mode)
{
    struct tmpfs_node *n = kcalloc(1, sizeof(*n));

    if (n == NULL)
        return NULL;
    n->ino = fs->next_ino++;
    n->mode = mode;
    n->nlink = S_ISDIR(mode) ? 2 : 1;
    n->atime = n->mtime = n->ctime = time_now();
    n->next_seq = 2;

    return n;
}

static void file_shrink(struct tmpfs *fs, struct tmpfs_node *n, uint32_t size)
{
    uint32_t keep = (size + PAGE_SIZE - 1) / PAGE_SIZE;

    for (uint32_t i = keep; i < n->npages; i++) {
        if (n->pages[i] != NULL) {
            pmm_free(virt_to_phys(n->pages[i]));
            n->pages[i] = NULL;
            fs->pages_used--;
        }
    }
    /* The tail of the last page kept must read as zeros if the file grows again */
    if (size % PAGE_SIZE && keep > 0 && keep <= n->npages && n->pages[keep - 1] != NULL)
        memset(n->pages[keep - 1] + size % PAGE_SIZE, 0, PAGE_SIZE - size % PAGE_SIZE);
    n->size = size;
}

static void node_free(struct tmpfs *fs, struct tmpfs_node *n)
{
    file_shrink(fs, n, 0);
    kfree(n->pages);
    kfree(n->link);
    kfree(n);
}

/* Vnode of a node, from the cache or new */
static int node_vnode(struct mount *m, struct tmpfs_node *n, struct vnode **out)
{
    struct vnode *vp = vnode_find(m, n->ino);

    if (vp == NULL) {
        vp = vnode_new(m, n->ino, n->mode, &tmpfs_vnode_ops, n);
        if (vp == NULL)
            return -ENOMEM;
        vp->uid = n->uid;
        vp->gid = n->gid;
    }
    *out = vp;

    return 0;
}

static struct tmpfs_dirent *dir_find(struct tmpfs_node *dir, const char *name, struct tmpfs_dirent ***link)
{
    struct tmpfs_dirent **l = &dir->entries;

    for (; *l != NULL; l = &(*l)->next) {
        if (!strcmp((*l)->name, name)) {
            if (link != NULL)
                *link = l;
            return *l;
        }
    }

    return NULL;
}

static int dir_add(struct tmpfs_node *dir, const char *name, struct tmpfs_node *n)
{
    size_t len = strlen(name);
    struct tmpfs_dirent *d = kalloc(sizeof(*d) + len + 1), **tail;

    if (d == NULL)
        return -ENOMEM;
    memcpy(d->name, name, len + 1);
    d->node = n;
    d->next = NULL;
    d->seq = dir->next_seq++;
    for (tail = &dir->entries; *tail != NULL; tail = &(*tail)->next)
        ;
    *tail = d;
    dir->mtime = dir->ctime = time_now();
    if (S_ISDIR(n->mode)) {
        n->parent = dir;
        dir->nlink++;
    }

    return 0;
}

/* Unlinks an entry; the node is freed by the caller or its vnode */
static void dir_del(struct tmpfs_node *dir, struct tmpfs_dirent **link)
{
    struct tmpfs_dirent *d = *link;

    *link = d->next;
    if (S_ISDIR(d->node->mode))
        dir->nlink--;
    dir->mtime = dir->ctime = time_now();
    kfree(d);
}

/* One name less for n: when none is left its vnode goes out of the cache */
static void node_drop_link(struct mount *m, struct tmpfs_node *n)
{
    struct vnode *vp;

    n->nlink = S_ISDIR(n->mode) ? 0 : n->nlink - 1;
    n->ctime = time_now();
    if (n->nlink > 0)
        return;
    vp = vnode_find(m, n->ino);
    if (vp != NULL) {
        vnode_unhash(vp);
        vnode_put(vp);
    } else {
        node_free(m->priv, n);
    }
}

static int tmpfs_lookup(struct vnode *dvp, const char *name, struct vnode **out)
{
    struct tmpfs_node *dir = dvp->priv;
    struct tmpfs_dirent *d;

    if (!strcmp(name, ".."))
        return node_vnode(dvp->mnt, dir->parent != NULL ? dir->parent : dir, out);
    d = dir_find(dir, name, NULL);
    if (d == NULL)
        return -ENOENT;

    return node_vnode(dvp->mnt, d->node, out);
}

static int add_node(struct vnode *dvp, const char *name, mode_t mode, struct tmpfs_node **out)
{
    struct tmpfs_node *dir = dvp->priv, *n;
    struct vattr va;
    int err;

    if (dir->nlink == 0)
        return -ENOENT;
    vfs_new_attr(dvp, mode, &va);
    n = node_new(fs_of(dvp), (mode & S_IFMT) | va.mode);
    if (n == NULL)
        return -ENOMEM;
    n->uid = va.uid;
    n->gid = va.gid;
    err = dir_add(dir, name, n);
    if (err) {
        kfree(n);
        return err;
    }
    *out = n;

    return 0;
}

static int tmpfs_create(struct vnode *dvp, const char *name, mode_t mode, struct vnode **out)
{
    struct tmpfs_node *n;
    int err = add_node(dvp, name, S_IFREG | (mode & 07777), &n);

    return err ? err : node_vnode(dvp->mnt, n, out);
}

static int tmpfs_mkdir(struct vnode *dvp, const char *name, mode_t mode)
{
    struct tmpfs_node *n;

    return add_node(dvp, name, S_IFDIR | (mode & 07777), &n);
}

static int tmpfs_mksock(struct vnode *dvp, const char *name, mode_t mode, struct vnode **out)
{
    struct tmpfs_node *n;
    int err = add_node(dvp, name, S_IFSOCK | (mode & 07777), &n);

    return err ? err : node_vnode(dvp->mnt, n, out);
}

static int tmpfs_symlink(struct vnode *dvp, const char *name, const char *target)
{
    struct tmpfs_node *n;
    char *link = strdup(target);
    int err;

    if (link == NULL)
        return -ENOMEM;
    err = add_node(dvp, name, S_IFLNK | 0777, &n);
    if (err) {
        kfree(link);
        return err;
    }
    n->link = link;
    n->size = (uint32_t) strlen(link);

    return 0;
}

static int tmpfs_link(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct tmpfs_node *n = vp->priv;
    int err = dir_add(dvp->priv, name, n);

    if (!err) {
        n->nlink++;
        n->ctime = time_now();
    }

    return err;
}

static int tmpfs_unlink(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct tmpfs_dirent **link;

    (void) vp;
    if (dir_find(dvp->priv, name, &link) == NULL)
        return -ENOENT;
    {
        struct tmpfs_node *n = (*link)->node;

        dir_del(dvp->priv, link);
        node_drop_link(dvp->mnt, n);
    }

    return 0;
}

static int tmpfs_rmdir(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct tmpfs_node *n = vp->priv;
    struct tmpfs_dirent **link;

    if (n->entries != NULL)
        return -ENOTEMPTY;
    if (dir_find(dvp->priv, name, &link) == NULL)
        return -ENOENT;
    dir_del(dvp->priv, link);
    node_drop_link(dvp->mnt, n);

    return 0;
}

static int tmpfs_rename(struct vnode *odvp, const char *oname, struct vnode *vp,
                        struct vnode *ndvp, const char *nname, struct vnode *target)
{
    struct tmpfs_node *odir = odvp->priv, *ndir = ndvp->priv, *n = vp->priv;
    struct tmpfs_dirent **link;
    int err;

    if (target == vp)
        return 0;
    if (target != NULL) {
        struct tmpfs_node *t = target->priv;

        if (S_ISDIR(t->mode) && t->entries != NULL)
            return -ENOTEMPTY;
        if (dir_find(ndir, nname, &link) == NULL)
            return -ENOENT;
        dir_del(ndir, link);
        node_drop_link(ndvp->mnt, t);
    }
    if (dir_find(odir, oname, &link) == NULL)
        return -ENOENT;
    err = dir_add(ndir, nname, n);
    if (err)
        return err;
    /* The entry may have moved in the list: find it again */
    dir_find(odir, oname, &link);
    dir_del(odir, link);
    n->ctime = time_now();

    return 0;
}

static int tmpfs_readlink(struct vnode *vp, char *buf, size_t size)
{
    struct tmpfs_node *n = vp->priv;
    size_t len = MIN(size, (size_t) n->size);

    memcpy(buf, n->link, len);

    return (int) len;
}

static ssize_t tmpfs_read(struct vnode *vp, struct file *f, void *buf, size_t count, off_t off)
{
    struct tmpfs_node *n = vp->priv;
    uint8_t *out = buf;
    size_t done = 0;

    (void) f;
    if ((uint32_t) off >= n->size)
        return 0;
    count = MIN(count, n->size - (uint32_t) off);
    while (done < count) {
        uint32_t pos = (uint32_t) off + (uint32_t) done;
        uint32_t page = pos / PAGE_SIZE, in = pos % PAGE_SIZE;
        size_t chunk = MIN(count - done, (size_t) (PAGE_SIZE - in));

        if (page < n->npages && n->pages[page] != NULL)
            memcpy(out + done, n->pages[page] + in, chunk);
        else
            memset(out + done, 0, chunk);
        done += chunk;
    }
    n->atime = time_now();

    return (ssize_t) done;
}

/* Makes the page array cover pages entries */
static int pages_reserve(struct tmpfs_node *n, uint32_t pages)
{
    uint8_t **p;
    uint32_t cap;

    if (pages <= n->npages)
        return 0;
    cap = MAX(pages, n->npages * 2);
    p = krealloc(n->pages, cap * sizeof(*p));
    if (p == NULL)
        return -ENOMEM;
    memset(p + n->npages, 0, (cap - n->npages) * sizeof(*p));
    n->pages = p;
    n->npages = cap;

    return 0;
}

/* Fills a hole */
static int page_alloc(struct tmpfs *fs, struct tmpfs_node *n, uint32_t page)
{
    uintptr_t frame;

    if (n->pages[page] != NULL)
        return 0;
    frame = fs->pages_used < fs->pages_max ? pmm_alloc_zero() : 0;
    if (frame == 0)
        return -ENOSPC;
    n->pages[page] = phys_to_virt(frame);
    fs->pages_used++;

    return 0;
}

static ssize_t tmpfs_write(struct vnode *vp, struct file *f, const void *buf, size_t count, off_t off)
{
    struct tmpfs *fs = fs_of(vp);
    struct tmpfs_node *n = vp->priv;
    const uint8_t *in = buf;
    size_t done = 0;
    int err;

    (void) f;
    if ((uint32_t) off > n->size)
        file_shrink(fs, n, n->size);
    err = pages_reserve(n, (uint32_t) ((off + (off_t) count + PAGE_SIZE - 1) / PAGE_SIZE));
    if (err)
        return err;
    while (done < count) {
        uint32_t pos = (uint32_t) off + (uint32_t) done;
        uint32_t page = pos / PAGE_SIZE, at = pos % PAGE_SIZE;
        size_t chunk = MIN(count - done, (size_t) (PAGE_SIZE - at));

        if (page_alloc(fs, n, page))
            break;
        memcpy(n->pages[page] + at, in + done, chunk);
        done += chunk;
    }
    if (done == 0)
        return -ENOSPC;
    if ((uint32_t) off + done > n->size)
        n->size = (uint32_t) off + (uint32_t) done;
    n->mtime = n->ctime = time_now();

    return (ssize_t) done;
}

static int tmpfs_truncate(struct vnode *vp, off_t length)
{
    struct tmpfs_node *n = vp->priv;

    /* When it grows too: who maps the file may have written after its end */
    file_shrink(fs_of(vp), n, MIN((uint32_t) length, n->size));
    n->size = (uint32_t) length;
    n->mtime = n->ctime = time_now();

    return 0;
}

static int tmpfs_getpage(struct vnode *vp, uint32_t index, uintptr_t *frame)
{
    struct tmpfs_node *n = vp->priv;

    if (index >= ALIGN_UP(n->size, PAGE_SIZE) / PAGE_SIZE)
        return -EFAULT;
    if (pages_reserve(n, index + 1))
        return -ENOMEM;
    if (page_alloc(fs_of(vp), n, index))
        return -ENOSPC;
    *frame = virt_to_phys(n->pages[index]);

    return 0;
}

static int tmpfs_readdir(struct vnode *dvp, off_t *pos, filldir_t fill, void *ctx)
{
    struct tmpfs_node *dir = dvp->priv;

    for (struct tmpfs_dirent *d = dir->entries; d != NULL; d = d->next) {
        if ((off_t) d->seq < *pos)
            continue;
        if (fill(ctx, d->name, d->node->ino, mode_to_dtype(d->node->mode), (off_t) d->seq + 1))
            break;
        *pos = (off_t) d->seq + 1;
    }

    return 0;
}

static int tmpfs_getattr(struct vnode *vp, struct stat *st)
{
    struct tmpfs_node *n = vp->priv;
    uint32_t pages = 0;

    for (uint32_t i = 0; i < n->npages; i++)
        if (n->pages[i] != NULL)
            pages++;
    st->st_mode = n->mode;
    st->st_nlink = (__b_nlink_t) n->nlink;
    st->st_size = S_ISDIR(n->mode) ? PAGE_SIZE : (off_t) n->size;
    st->st_blksize = PAGE_SIZE;
    st->st_blocks = (long) (pages * (PAGE_SIZE / 512));
    st->st_atime = (__b_time_t) n->atime;
    st->st_mtime = (__b_time_t) n->mtime;
    st->st_ctime = (__b_time_t) n->ctime;

    return 0;
}

static int tmpfs_setattr(struct vnode *vp, const struct vattr *va)
{
    struct tmpfs_node *n = vp->priv;

    if (va->mask & VA_MODE) {
        n->mode = (n->mode & S_IFMT) | (va->mode & 07777);
        vp->mode = n->mode;
    }
    if (va->mask & VA_OWNER) {
        vp->uid = n->uid = va->uid;
        vp->gid = n->gid = va->gid;
    }
    if (va->mask & VA_ATIME)
        n->atime = va->atime;
    if (va->mask & VA_MTIME)
        n->mtime = va->mtime;
    n->ctime = time_now();

    return 0;
}

static void tmpfs_inactive(struct vnode *vp)
{
    struct tmpfs_node *n = vp->priv;

    if (n->nlink == 0)
        node_free(fs_of(vp), n);
}

static const struct vnode_ops tmpfs_vnode_ops = {
    .lookup = tmpfs_lookup,
    .create = tmpfs_create,
    .mkdir = tmpfs_mkdir,
    .mksock = tmpfs_mksock,
    .unlink = tmpfs_unlink,
    .rmdir = tmpfs_rmdir,
    .rename = tmpfs_rename,
    .link = tmpfs_link,
    .symlink = tmpfs_symlink,
    .readlink = tmpfs_readlink,
    .read = tmpfs_read,
    .write = tmpfs_write,
    .truncate = tmpfs_truncate,
    .getpage = tmpfs_getpage,
    .readdir = tmpfs_readdir,
    .getattr = tmpfs_getattr,
    .setattr = tmpfs_setattr,
    .inactive = tmpfs_inactive,
};

static int tmpfs_statvfs(struct mount *m, struct statvfs *st)
{
    struct tmpfs *fs = m->priv;

    st->f_bsize = st->f_frsize = PAGE_SIZE;
    st->f_blocks = fs->pages_max;
    st->f_bfree = st->f_bavail = fs->pages_max - fs->pages_used;
    st->f_files = fs->pages_max;
    st->f_ffree = st->f_favail = fs->pages_max - fs->pages_used;

    return 0;
}

static void tree_free(struct tmpfs *fs, struct tmpfs_node *n)
{
    while (n->entries != NULL) {
        struct tmpfs_dirent *d = n->entries;
        struct tmpfs_node *child = d->node;

        n->entries = d->next;
        kfree(d);
        if (S_ISDIR(child->mode))
            tree_free(fs, child);
        else if (--child->nlink <= 0)
            node_free(fs, child);
    }
    node_free(fs, n);
}

static void tmpfs_unmount(struct mount *m)
{
    struct tmpfs *fs = m->priv;

    /* The root vnode is gone already but its node is still in the tree */
    tree_free(fs, fs->root);
    kfree(fs);
}

static const struct fs_ops tmpfs_fs_ops = {
    .statvfs = tmpfs_statvfs,
    .unmount = tmpfs_unmount,
};

static int tmpfs_mount(struct mount *m, const char *source, const void *data)
{
    struct tmpfs *fs = kcalloc(1, sizeof(*fs));

    (void) source;
    (void) data;
    if (fs == NULL)
        return -ENOMEM;
    fs->next_ino = 1;
    /* At most half of the RAM */
    fs->pages_max = pmm_total_frames() / 2;
    fs->root = node_new(fs, S_IFDIR | 01777);
    if (fs->root == NULL) {
        kfree(fs);
        return -ENOMEM;
    }
    m->priv = fs;
    m->root = vnode_new(m, fs->root->ino, fs->root->mode, &tmpfs_vnode_ops, fs->root);
    if (m->root == NULL) {
        kfree(fs->root);
        kfree(fs);
        return -ENOMEM;
    }
    m->ops = &tmpfs_fs_ops;

    return 0;
}

const struct fs_type tmpfs_fs_type = {
    .name = "tmpfs",
    .mount = tmpfs_mount,
};
