/* ext2: mount and vnode operations (the format is in ext2.h) */

#include <fs/ext2/ext2.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>
#include <butos/mount.h>

#define SUPER_OFFSET    1024
/* The cache takes 1/64 of the memory, between these */
#define CACHE_MIN       (1024 * 1024)
#define CACHE_MAX       (64 * 1024 * 1024)
/* Access times are updated when they are older than the last change, or than this */
#define ATIME_PERIOD    86400

static const struct vnode_ops ext2_vnode_ops;
static const struct vnode_ops ext2_special_ops;

int ext2_corrupt(struct ext2_fs *fs, const char *what, uint32_t where)
{
    printk("ext2: %s: %s (%u)\n", fs->dev->name, what, where);
    fs->state |= EXT2_ERRORS;
    fs->sb.s_state |= EXT2_ERRORS;
    fs->super_dirty = 1;

    return -EIO;
}

/* ---- superblock ---- */

static int put_super(struct ext2_fs *fs)
{
    uint32_t gdt = fs->sb.s_first_data_block + 1, per = fs->bsize / sizeof(struct ext2_group);
    struct buf *b = bread(fs->bc, SUPER_OFFSET / fs->bsize);

    if (b == NULL)
        return -EIO;
    memcpy(b->data + SUPER_OFFSET % fs->bsize, &fs->sb, sizeof(fs->sb));
    bdirty(fs->bc, b);
    brelse(b);
    for (uint32_t g = 0; g < fs->ngroups; g += per) {
        b = bread(fs->bc, gdt + g / per);
        if (b == NULL)
            return -EIO;
        memcpy(b->data, &fs->groups[g], MIN(per, fs->ngroups - g) * sizeof(struct ext2_group));
        bdirty(fs->bc, b);
        brelse(b);
    }
    fs->super_dirty = 0;

    return 0;
}

static int sync_fs(struct ext2_fs *fs)
{
    int err = 0, r;

    if (fs->mnt->flags & MS_RDONLY)
        return 0;
    if (fs->super_dirty) {
        fs->sb.s_wtime = time_now();
        err = put_super(fs);
    }
    r = bcache_sync(fs->bc);

    return err ? err : r;
}

/* ---- inodes and vnodes ---- */

static uint32_t node_uid(const struct ext2_node *n)
{
    return n->raw.i_uid | ((uint32_t) n->raw.i_uid_high << 16);
}

static uint32_t node_gid(const struct ext2_node *n)
{
    return n->raw.i_gid | ((uint32_t) n->raw.i_gid_high << 16);
}

static void node_set_owner(struct ext2_node *n, uid_t uid, gid_t gid)
{
    n->raw.i_uid = (uint16_t) uid;
    n->raw.i_uid_high = (uint16_t) (uid >> 16);
    n->raw.i_gid = (uint16_t) gid;
    n->raw.i_gid_high = (uint16_t) (gid >> 16);
}

/* Links and devices may have something else where the others have pointers to blocks */
static int has_blocks(const struct ext2_node *n)
{
    mode_t mode = n->raw.i_mode;

    return S_ISREG(mode) || S_ISDIR(mode) || (S_ISLNK(mode) && n->raw.i_size >= EXT2_FAST_LINK);
}

/* The file has neither names nor users: it goes */
static void node_release(struct ext2_fs *fs, struct ext2_node *n)
{
    if (has_blocks(n))
        ext2_shrink(fs, n, 0);
    n->raw.i_size = 0;
    n->raw.i_links_count = 0;
    n->raw.i_dtime = time_now();
    ext2_node_flush(fs, n);
    ext2_inode_free(fs, n->ino, S_ISDIR(n->raw.i_mode));
}

static void orphan_add(struct ext2_fs *fs, struct ext2_node *n)
{
    n->raw.i_dtime = fs->sb.s_last_orphan;
    n->orphan_next = fs->orphans;
    fs->orphans = n;
    fs->sb.s_last_orphan = n->ino;
    fs->super_dirty = 1;
    ext2_node_flush(fs, n);
}

static void orphan_remove(struct ext2_fs *fs, struct ext2_node *n)
{
    struct ext2_node *prev = fs->orphans;
    uint32_t next = n->orphan_next != NULL ? n->orphan_next->ino : 0;

    if (prev == n) {
        fs->orphans = n->orphan_next;
        fs->sb.s_last_orphan = next;
        fs->super_dirty = 1;
        return;
    }
    while (prev != NULL && prev->orphan_next != n)
        prev = prev->orphan_next;
    if (prev == NULL)
        return;
    prev->orphan_next = n->orphan_next;
    prev->raw.i_dtime = next;
    ext2_node_flush(fs, prev);
}

/* Files that were open without a name when the machine stopped */
static void free_orphans(struct ext2_fs *fs)
{
    struct ext2_node *n = kalloc(sizeof(*n));
    uint32_t count = 0;

    while (n != NULL && fs->sb.s_last_orphan && count <= fs->sb.s_inodes_count) {
        uint32_t next;

        if (ext2_node_load(fs, fs->sb.s_last_orphan, n))
            break;
        next = n->raw.i_dtime;
        if (n->raw.i_links_count == 0 && n->raw.i_mode != 0) {
            node_release(fs, n);
            count++;
        }
        fs->sb.s_last_orphan = next;
        fs->super_dirty = 1;
    }
    kfree(n);
    if (count)
        printk("ext2: %s: %u deleted files were still open\n", fs->dev->name, count);
}

static int ino_vnode(struct ext2_fs *fs, uint32_t ino, struct vnode **out)
{
    struct vnode *vp = vnode_find(fs->mnt, ino);
    struct ext2_node *n;
    mode_t mode;
    int err;

    if (vp != NULL) {
        *out = vp;
        return 0;
    }
    n = kalloc(sizeof(*n));
    if (n == NULL)
        return -ENOMEM;
    err = ext2_node_load(fs, ino, n);
    mode = n->raw.i_mode;
    if (!err && (n->raw.i_links_count == 0 || (mode & S_IFMT) == 0))
        err = ext2_corrupt(fs, "a name of a deleted inode", ino);
    if (!err && S_ISREG(mode) && (n->raw.i_size_high || n->raw.i_size > 0x7FFFFFFF))
        err = -EOVERFLOW;
    if (!err) {
        vp = vnode_new(fs->mnt, ino, mode,
                       S_ISREG(mode) || S_ISDIR(mode) || S_ISLNK(mode) ? &ext2_vnode_ops : &ext2_special_ops, n);
        if (vp == NULL)
            err = -ENOMEM;
    }
    if (err) {
        kfree(n);
        return err;
    }
    vp->uid = node_uid(n);
    vp->gid = node_gid(n);
    if (S_ISCHR(mode) || S_ISBLK(mode))
        vp->rdev = n->raw.i_block[0];
    *out = vp;

    return 0;
}

/* ---- vnode ops ---- */

static int ext2_lookup(struct vnode *dvp, const char *name, struct vnode **out)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    struct ext2_slot slot;
    int err = ext2_dir_find(fs, dvp->priv, name, &slot);

    return err ? err : ino_vnode(fs, slot.ino, out);
}

/* New inode for something to put in dvp, not on the disk yet */
static int new_node(struct vnode *dvp, mode_t mode, struct ext2_node *n)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    struct vattr va;
    uint32_t ino;
    int err;

    if (((struct ext2_node *) dvp->priv)->raw.i_links_count == 0)
        return -ENOENT;
    err = ext2_inode_alloc(fs, (dvp->ino - 1) / fs->sb.s_inodes_per_group, S_ISDIR(mode), &ino);
    if (err)
        return err;
    vfs_new_attr(dvp, mode, &va);
    memset(n, 0, sizeof(*n));
    n->ino = ino;
    n->raw.i_mode = (uint16_t) ((mode & S_IFMT) | va.mode);
    node_set_owner(n, va.uid, va.gid);
    n->raw.i_links_count = S_ISDIR(mode) ? 2 : 1;
    n->raw.i_atime = n->raw.i_mtime = n->raw.i_ctime = time_now();
    n->raw.i_generation = fs->next_generation++;

    return 0;
}

/* Writes the inode and gives it its name; if it can't be, nothing is left */
static int add_node(struct vnode *dvp, const char *name, struct ext2_node *n, struct vnode **out)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    int err = ext2_node_flush(fs, n);

    if (!err)
        err = ext2_dir_add(fs, dvp->priv, name, n->ino, n->raw.i_mode);
    if (err)
        node_release(fs, n);
    else if (out != NULL)
        err = ino_vnode(fs, n->ino, out);

    return err;
}

static int ext2_create(struct vnode *dvp, const char *name, mode_t mode, struct vnode **out)
{
    struct ext2_node n;
    int err = new_node(dvp, S_IFREG | mode, &n);

    if (!err)
        err = add_node(dvp, name, &n, out);
    if (!err)
        ((struct ext2_node *) (*out)->priv)->written = 1;

    return err;
}

static int ext2_mksock(struct vnode *dvp, const char *name, mode_t mode, struct vnode **out)
{
    struct ext2_node n;
    int err = new_node(dvp, S_IFSOCK | mode, &n);

    if (!err)
        err = add_node(dvp, name, &n, out);
    sync_fs(ext2_fs_of(dvp));

    return err;
}

static int ext2_mkdir(struct vnode *dvp, const char *name, mode_t mode)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    struct ext2_node *dir = dvp->priv, n;
    int err;

    if (dir->raw.i_links_count >= EXT2_LINK_MAX)
        return -EMLINK;
    err = new_node(dvp, S_IFDIR | mode, &n);
    if (err)
        return err;
    err = ext2_dir_init(fs, &n, dvp->ino);
    if (err)
        node_release(fs, &n);
    else
        err = add_node(dvp, name, &n, NULL);
    if (!err) {
        dir->raw.i_links_count++;
        ext2_node_flush(fs, dir);
    }
    sync_fs(fs);

    return err;
}

static int ext2_symlink(struct vnode *dvp, const char *name, const char *target)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    size_t len = strlen(target);
    struct ext2_node n;
    int err;

    if (len > fs->bsize - 1)
        return -ENAMETOOLONG;
    err = new_node(dvp, S_IFLNK | 0777, &n);
    if (err)
        return err;
    if (len < EXT2_FAST_LINK) {
        memcpy(n.raw.i_block, target, len);
        n.raw.i_size = (uint32_t) len;
    } else {
        ssize_t r = ext2_file_write(fs, &n, target, len, 0);

        /* It is a single block: all or nothing */
        if (r < 0) {
            node_release(fs, &n);
            err = (int) r;
        }
    }
    if (!err)
        err = add_node(dvp, name, &n, NULL);
    sync_fs(fs);

    return err;
}

static int ext2_readlink(struct vnode *vp, char *buf, size_t size)
{
    struct ext2_node *n = vp->priv;
    size_t len = MIN(size, (size_t) n->raw.i_size);

    if (n->raw.i_size >= EXT2_FAST_LINK)
        return (int) ext2_file_read(ext2_fs_of(vp), n, buf, size, 0);
    memcpy(buf, n->raw.i_block, len);

    return (int) len;
}

static int ext2_link(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    struct ext2_node *n = vp->priv;
    int err;

    if (n->raw.i_links_count == 0)
        return -ENOENT;
    if (n->raw.i_links_count >= EXT2_LINK_MAX)
        return -EMLINK;
    err = ext2_dir_add(fs, dvp->priv, name, n->ino, n->raw.i_mode);
    if (!err) {
        n->raw.i_links_count++;
        n->raw.i_ctime = time_now();
        ext2_node_flush(fs, n);
    }
    sync_fs(fs);

    return err;
}

/* A name of vp is gone; a directory only has one */
static void drop_link(struct ext2_fs *fs, struct vnode *vp)
{
    struct ext2_node *n = vp->priv;

    n->raw.i_ctime = time_now();
    n->raw.i_links_count = S_ISDIR(vp->mode) ? 0 : (uint16_t) (n->raw.i_links_count - 1);
    if (n->raw.i_links_count == 0) {
        /* The storage goes with the last reference (ext2_inactive) */
        vnode_unhash(vp);
        orphan_add(fs, n);
    } else {
        ext2_node_flush(fs, n);
    }
}

static void add_links(struct ext2_fs *fs, struct ext2_node *dir, int count)
{
    dir->raw.i_links_count = (uint16_t) (dir->raw.i_links_count + count);
    ext2_node_flush(fs, dir);
}

static int ext2_unlink(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    struct ext2_slot slot;
    int err = ext2_dir_find(fs, dvp->priv, name, &slot);

    if (!err)
        err = ext2_dir_remove(fs, dvp->priv, &slot);
    if (!err) {
        drop_link(fs, vp);
        if (S_ISDIR(vp->mode))
            add_links(fs, dvp->priv, -1);
    }
    /* If nobody but the caller has the file it goes now, and that will sync */
    if (vp->refcount > 1 || !vp->unlinked)
        sync_fs(fs);

    return err;
}

static int ext2_rmdir(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct ext2_fs *fs = ext2_fs_of(dvp);
    int err = ext2_dir_empty(fs, vp->priv);

    if (err < 0)
        return err;
    if (err == 0)
        return -ENOTEMPTY;

    return ext2_unlink(dvp, name, vp);
}

static int ext2_rename(struct vnode *odvp, const char *oname, struct vnode *vp,
                       struct vnode *ndvp, const char *nname, struct vnode *target)
{
    struct ext2_fs *fs = ext2_fs_of(odvp);
    struct ext2_node *od = odvp->priv, *nd = ndvp->priv, *n = vp->priv;
    int moved = S_ISDIR(vp->mode) && odvp != ndvp;
    struct ext2_slot slot;
    int err;

    if (target == vp)
        return 0;       /* two names of the same file */
    if (moved && target == NULL && nd->raw.i_links_count >= EXT2_LINK_MAX)
        return -EMLINK;
    if (target != NULL && S_ISDIR(target->mode)) {
        err = ext2_dir_empty(fs, target->priv);
        if (err <= 0)
            return err < 0 ? err : -ENOTEMPTY;
    }
    /* The new name first: whatever happens, the file has one */
    if (target != NULL) {
        err = ext2_dir_find(fs, nd, nname, &slot);
        if (!err)
            err = ext2_dir_replace(fs, nd, &slot, n->ino, n->raw.i_mode);
    } else {
        err = ext2_dir_add(fs, nd, nname, n->ino, n->raw.i_mode);
    }
    if (!err)
        err = ext2_dir_find(fs, od, oname, &slot);
    if (!err)
        err = ext2_dir_remove(fs, od, &slot);
    if (!err && moved) {
        err = ext2_dir_find(fs, n, "..", &slot);
        if (!err)
            err = ext2_dir_replace(fs, n, &slot, nd->ino, nd->raw.i_mode);
        add_links(fs, od, -1);
        add_links(fs, nd, 1);
    }
    if (!err && target != NULL) {
        drop_link(fs, target);
        if (S_ISDIR(target->mode))
            add_links(fs, nd, -1);
    }
    n->raw.i_ctime = time_now();
    ext2_node_flush(fs, n);
    sync_fs(fs);

    return err;
}

static ssize_t ext2_read(struct vnode *vp, struct file *f, void *buf, size_t count, off_t off)
{
    struct ext2_fs *fs = ext2_fs_of(vp);
    struct ext2_node *n = vp->priv;
    ssize_t r = ext2_file_read(fs, n, buf, count, (uint32_t) off);
    uint32_t now = time_now();

    if (f != NULL && r > 0 && !(vp->mnt->flags & MS_RDONLY) && n->raw.i_atime != now &&
        (n->raw.i_atime <= n->raw.i_mtime || n->raw.i_atime + ATIME_PERIOD < now)) {
        n->raw.i_atime = now;
        ext2_node_flush(fs, n);
    }

    return r;
}

static ssize_t ext2_write(struct vnode *vp, struct file *f, const void *buf, size_t count, off_t off)
{
    struct ext2_node *n = vp->priv;

    (void) f;
    n->written = 1;

    return ext2_file_write(ext2_fs_of(vp), n, buf, count, (uint32_t) off);
}

static int ext2_truncate(struct vnode *vp, off_t length)
{
    struct ext2_node *n = vp->priv;

    if (length < 0)
        return -EINVAL;
    n->written = 1;

    return ext2_file_truncate(ext2_fs_of(vp), n, (uint32_t) length);
}

static int ext2_readdir(struct vnode *dvp, off_t *pos, filldir_t fill, void *ctx)
{
    if (dvp->unlinked || *pos < 2)
        return 0;

    return ext2_dir_read(ext2_fs_of(dvp), dvp->priv, pos, fill, ctx);
}

static int ext2_getattr(struct vnode *vp, struct stat *st)
{
    const struct ext2_node *n = vp->priv;

    st->st_nlink = (__b_nlink_t) n->raw.i_links_count;
    st->st_size = (off_t) n->raw.i_size;
    st->st_blksize = (__b_blksize_t) ext2_fs_of(vp)->bsize;
    st->st_blocks = (__b_blkcnt_t) n->raw.i_blocks;
    st->st_atime = (__b_time_t) n->raw.i_atime;
    st->st_mtime = (__b_time_t) n->raw.i_mtime;
    st->st_ctime = (__b_time_t) n->raw.i_ctime;

    return 0;
}

static int ext2_setattr(struct vnode *vp, const struct vattr *va)
{
    struct ext2_fs *fs = ext2_fs_of(vp);
    struct ext2_node *n = vp->priv;

    if (va->mask & VA_MODE) {
        n->raw.i_mode = (uint16_t) ((n->raw.i_mode & S_IFMT) | (va->mode & 07777));
        vp->mode = n->raw.i_mode;
    }
    if (va->mask & VA_OWNER) {
        node_set_owner(n, va->uid, va->gid);
        vp->uid = va->uid;
        vp->gid = va->gid;
    }
    if (va->mask & VA_ATIME)
        n->raw.i_atime = va->atime;
    if (va->mask & VA_MTIME)
        n->raw.i_mtime = va->mtime;
    n->raw.i_ctime = time_now();
    ext2_node_flush(fs, n);

    return sync_fs(fs);
}

static int ext2_fsync(struct vnode *vp)
{
    ((struct ext2_node *) vp->priv)->written = 0;

    return sync_fs(ext2_fs_of(vp));
}

static void ext2_close(struct vnode *vp, struct file *f)
{
    struct ext2_node *n = vp->priv;

    (void) f;
    if (n->written) {
        n->written = 0;
        sync_fs(ext2_fs_of(vp));
    }
}

static void ext2_inactive(struct vnode *vp)
{
    struct ext2_fs *fs = ext2_fs_of(vp);
    struct ext2_node *n = vp->priv;

    if (vp->unlinked && !(vp->mnt->flags & MS_RDONLY)) {
        orphan_remove(fs, n);
        node_release(fs, n);
        sync_fs(fs);
    }
    kfree(n);
}

static const struct vnode_ops ext2_vnode_ops = {
    .lookup = ext2_lookup,
    .create = ext2_create,
    .mkdir = ext2_mkdir,
    .mksock = ext2_mksock,
    .unlink = ext2_unlink,
    .rmdir = ext2_rmdir,
    .rename = ext2_rename,
    .link = ext2_link,
    .symlink = ext2_symlink,
    .readlink = ext2_readlink,
    .read = ext2_read,
    .write = ext2_write,
    .truncate = ext2_truncate,
    .cache_pages = 1,
    .readdir = ext2_readdir,
    .getattr = ext2_getattr,
    .setattr = ext2_setattr,
    .close = ext2_close,
    .fsync = ext2_fsync,
    .inactive = ext2_inactive,
};

/* Sockets, and what other systems may have left: pipes and devices that nobody opens here */
static const struct vnode_ops ext2_special_ops = {
    .getattr = ext2_getattr,
    .setattr = ext2_setattr,
    .inactive = ext2_inactive,
};

/* ---- mount ---- */

static int ext2_statvfs(struct mount *m, struct statvfs *st)
{
    const struct ext2_fs *fs = m->priv;
    const struct ext2_super *sb = &fs->sb;
    uint32_t inodes = sb->s_inodes_per_group / (fs->bsize / fs->inode_size);

    st->f_bsize = st->f_frsize = fs->bsize;
    /* Without the inode tables, which take most of what isn't for files */
    st->f_blocks = sb->s_blocks_count - fs->ngroups * (inodes + 2);
    st->f_bfree = sb->s_free_blocks_count;
    st->f_bavail = sb->s_free_blocks_count > sb->s_r_blocks_count ? sb->s_free_blocks_count - sb->s_r_blocks_count : 0;
    st->f_files = sb->s_inodes_count;
    st->f_ffree = st->f_favail = sb->s_free_inodes_count;
    st->f_namemax = NAME_MAX;

    return 0;
}

static int ext2_sync(struct mount *m)
{
    return sync_fs(m->priv);
}

/* From here on nothing changes anymore: what is on the disk is complete */
static void ext2_shutdown(struct mount *m)
{
    struct ext2_fs *fs = m->priv;

    if (m->flags & MS_RDONLY)
        return;
    while (fs->orphans != NULL) {
        struct ext2_node *n = fs->orphans;

        orphan_remove(fs, n);
        node_release(fs, n);
    }
    fs->sb.s_state = fs->state;
    fs->super_dirty = 1;
    sync_fs(fs);
    m->flags |= MS_RDONLY;
}

static void ext2_unmount(struct mount *m)
{
    struct ext2_fs *fs = m->priv;

    ext2_shutdown(m);
    bcache_destroy(fs->bc);
    fs->dev->mounted = 0;
    kfree(fs->groups);
    kfree(fs);
}

static const struct fs_ops ext2_fs_ops = {
    .statvfs = ext2_statvfs,
    .sync = ext2_sync,
    .shutdown = ext2_shutdown,
    .unmount = ext2_unmount,
};

/* Whether the superblock makes sense, completing fs with what comes from it */
static int check_super(struct ext2_fs *fs)
{
    const struct ext2_super *sb = &fs->sb;
    int rev0 = sb->s_rev_level == 0;

    if (sb->s_magic != EXT2_MAGIC || sb->s_log_block_size > 2)
        return -EINVAL;
    if (!rev0 && (sb->s_feature_incompat & ~EXT2_INCOMPAT_FILETYPE)) {
        printk("ext2: %s: features unknown here (%x)\n", fs->dev->name, sb->s_feature_incompat);
        return -EINVAL;
    }
    fs->bsize = 1024u << sb->s_log_block_size;
    fs->ptrs = fs->bsize / sizeof(uint32_t);
    fs->inode_size = rev0 ? sizeof(struct ext2_inode) : sb->s_inode_size;
    fs->first_ino = rev0 ? EXT2_FIRST_INO_REV0 : sb->s_first_ino;
    if (fs->inode_size < sizeof(struct ext2_inode) || fs->inode_size > fs->bsize ||
        (fs->inode_size & (fs->inode_size - 1)) || fs->first_ino <= EXT2_ROOT_INO ||
        sb->s_first_data_block != (fs->bsize == 1024 ? 1u : 0u) ||
        sb->s_blocks_per_group == 0 || sb->s_blocks_per_group > fs->bsize * 8 ||
        sb->s_inodes_per_group == 0 || sb->s_inodes_per_group > fs->bsize * 8 ||
        sb->s_blocks_count <= sb->s_first_data_block ||
        sb->s_blocks_count > fs->dev->sectors / (fs->bsize / BLK_SECTOR))
        return -EINVAL;
    fs->ngroups = (sb->s_blocks_count - sb->s_first_data_block + sb->s_blocks_per_group - 1) / sb->s_blocks_per_group;
    if (sb->s_inodes_count != fs->ngroups * sb->s_inodes_per_group)
        return -EINVAL;

    return 0;
}

static int load_groups(struct ext2_fs *fs)
{
    uint32_t per = fs->bsize / sizeof(struct ext2_group), tables = fs->sb.s_inodes_per_group * fs->inode_size / fs->bsize;

    fs->groups = kalloc(fs->ngroups * sizeof(struct ext2_group));
    if (fs->groups == NULL)
        return -ENOMEM;
    for (uint32_t g = 0; g < fs->ngroups; g += per) {
        struct buf *b = bread(fs->bc, fs->sb.s_first_data_block + 1 + g / per);

        if (b == NULL)
            return -EIO;
        memcpy(&fs->groups[g], b->data, MIN(per, fs->ngroups - g) * sizeof(struct ext2_group));
        brelse(b);
    }
    for (uint32_t g = 0; g < fs->ngroups; g++) {
        const struct ext2_group *gd = &fs->groups[g];

        if (gd->bg_block_bitmap >= fs->sb.s_blocks_count || gd->bg_inode_bitmap >= fs->sb.s_blocks_count ||
            gd->bg_inode_table >= fs->sb.s_blocks_count - tables)
            return -EINVAL;
    }

    return 0;
}

static int ext2_mount(struct mount *m, const char *source, const void *data)
{
    struct blk_device *dev = blk_find(source);
    struct ext2_fs *fs;
    size_t cache;
    int err;

    (void) data;
    if (dev == NULL)
        return -ENODEV;
    if (dev->mounted)
        return -EBUSY;
    fs = kcalloc(1, sizeof(*fs));
    if (fs == NULL)
        return -ENOMEM;
    fs->dev = dev;
    fs->mnt = m;
    if (dev->sectors < 8 || blk_read(dev, SUPER_OFFSET / BLK_SECTOR, sizeof(fs->sb) / BLK_SECTOR, &fs->sb)) {
        err = -EIO;
        goto fail;
    }
    err = check_super(fs);
    if (err)
        goto fail;
    if (fs->sb.s_rev_level && (fs->sb.s_feature_ro_compat & ~(EXT2_RO_SPARSE_SUPER | EXT2_RO_LARGE_FILE)))
        m->flags |= MS_RDONLY;

    cache = MIN(MAX(pmm_total_frames() / 16 * PAGE_SIZE, (size_t) CACHE_MIN), (size_t) CACHE_MAX);
    fs->bc = bcache_create(dev, cache / fs->bsize, fs->bsize);
    if (fs->bc == NULL) {
        err = -ENOMEM;
        goto fail;
    }
    err = load_groups(fs);
    if (err)
        goto fail;

    m->priv = fs;
    err = ino_vnode(fs, EXT2_ROOT_INO, &m->root);
    if (!err && !S_ISDIR(m->root->mode)) {
        vnode_put(m->root);
        err = -EINVAL;
    }
    if (err)
        goto fail;
    m->ops = &ext2_fs_ops;
    m->dev = dev->rdev;
    dev->mounted = 1;

    fs->state = fs->sb.s_state;
    fs->next_generation = time_now();
    if (!(fs->state & EXT2_VALID) || (fs->state & EXT2_ERRORS))
        printk("ext2: %s: %s, e2fsck should check it\n", dev->name,
               (fs->state & EXT2_ERRORS) ? "it has errors" : "it wasn't unmounted cleanly");
    if (!(m->flags & MS_RDONLY)) {
        free_orphans(fs);
        fs->sb.s_state &= (uint16_t) ~EXT2_VALID;
        fs->sb.s_mnt_count++;
        fs->sb.s_mtime = time_now();
        fs->super_dirty = 1;
        sync_fs(fs);
    }

    return 0;

fail:
    bcache_destroy(fs->bc);
    kfree(fs->groups);
    kfree(fs);

    return err;
}

const struct fs_type ext2_fs_type = {
    .name = "ext2",
    .mount = ext2_mount,
};
