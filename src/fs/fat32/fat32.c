#include <fs/fat32/fat32.h>
#include <fs/blk.h>
#include <drivers/rtc.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/stat.h>
#include <butos/mount.h>

/* Sectors in the buffer cache of a FAT32 mount */
#define FAT_CACHE_SECTORS   4096

#define BPB_BYTES_PER_SEC   0x0B
#define BPB_SEC_PER_CLUS    0x0D
#define BPB_RESERVED        0x0E
#define BPB_NUM_FATS        0x10
#define BPB_ROOT_ENTRIES    0x11
#define BPB_TOTAL16         0x13
#define BPB_FAT16_SIZE      0x16
#define BPB_TOTAL32         0x20
#define BPB_FAT32_SIZE      0x24
#define BPB_ROOT_CLUSTER    0x2C
#define BPB_FSINFO          0x30

#define FSI_LEAD_SIG        0x41615252
#define FSI_STRUC_SIG       0x61417272
#define FSI_FREE_COUNT      0x1E8
#define FSI_NEXT_FREE       0x1EC

static const struct vnode_ops fat_vnode_ops;
static const struct fs_ops fat_fs_ops;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t) (p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

uint32_t fat_entry_cluster(const struct fat_dirent *de)
{
    return ((uint32_t) de->cluster_hi << 16) | de->cluster_lo;
}

void fat_dir_node_init(struct fat_node *n, uint32_t first)
{
    memset(n, 0, sizeof(*n));
    n->first = first;
    n->attr = FAT_ATTR_DIR;
}

/* ---- time ---- */

static void fat_time_of(uint32_t t, uint16_t *date, uint16_t *time)
{
    struct rtc_civil c;

    time_to_civil(t, &c);
    if (c.year < 1980) {
        *date = (1 << 5) | 1;       /* 1980-01-01 */
        *time = 0;
        return;
    }
    if (c.year > 2107)
        c.year = 2107;
    *date = (uint16_t) (((c.year - 1980) << 9) | (c.month << 5) | c.day);
    *time = (uint16_t) ((c.hour << 11) | (c.minute << 5) | (c.second / 2));
}

static uint32_t fat_unix_time(uint16_t date, uint16_t time)
{
    struct rtc_civil c;

    if (date == 0)
        return 0;
    c.year = 1980 + (date >> 9);
    c.month = (date >> 5) & 15;
    c.day = date & 31;
    c.hour = time >> 11;
    c.minute = (time >> 5) & 63;
    c.second = (time & 31) * 2;
    if (c.month < 1 || c.month > 12 || c.day < 1 || c.hour > 23 || c.minute > 59)
        return 0;

    return civil_to_time(&c);
}

static void node_touch(struct fat_node *n, int modify)
{
    uint16_t date, time;

    fat_time_of(time_now(), &date, &time);
    n->adate = date;
    if (modify) {
        n->mdate = date;
        n->mtime = time;
    }
}

/* ---- nodes ---- */

static struct fat_fs *vfs_fs(struct vnode *vp)
{
    return vp->mnt->priv;
}

static uint32_t file_ino(struct fat_node *n)
{
    return FAT_FILE_INO | (n->ent_lba * (BLK_SECTOR / FAT_SLOT_SIZE) + n->ent_off / FAT_SLOT_SIZE);
}

/* ---- owner and permission bits ---- */

static int has_meta(uint8_t tenth)
{
    return (tenth & FAT_META_MASK) == FAT_META;
}

static void meta_get(const struct fat_node *n, struct vattr *va)
{
    mode_t ro = (n->attr & (FAT_ATTR_RO | FAT_ATTR_DIR)) == FAT_ATTR_RO ? 0222 : 0;

    if (has_meta(n->ctime_tenth)) {
        uint32_t low = n->ctime | ((uint32_t) n->cdate << 16);

        va->mode = low & 07777;
        va->uid = (low >> 12) & 0xFFF;
        va->gid = (low >> 24) | ((uint32_t) (n->ctime_tenth & ~FAT_META_MASK) << 8);
        /* Made read-only by another system */
        if (va->mode & S_IWUSR)
            va->mode &= ~ro;
    } else {
        va->mode = 0755 & ~ro;
        va->uid = va->gid = 0;
    }
    if (va->uid == FAT_ID_NOBODY)
        va->uid = ID_NOBODY;
    if (va->gid == FAT_ID_NOBODY)
        va->gid = ID_NOBODY;
}

static int id_fits(uid_t id)
{
    return id <= FAT_ID_MAX || id == ID_NOBODY;
}

/* -EOVERFLOW if the owner can't be written on the disk */
static int meta_set(const struct vattr *va, struct fat_dirent *de)
{
    uint32_t uid = va->uid == ID_NOBODY ? FAT_ID_NOBODY : va->uid;
    uint32_t gid = va->gid == ID_NOBODY ? FAT_ID_NOBODY : va->gid;
    uint32_t low = (va->mode & 07777) | (uid << 12) | (gid << 24);

    if (!id_fits(va->uid) || !id_fits(va->gid))
        return -EOVERFLOW;
    de->ctime_tenth = (uint8_t) (FAT_META | (gid >> 8));
    de->ctime = (uint16_t) (low & 0xFFFF);
    de->cdate = (uint16_t) (low >> 16);

    return 0;
}

static void vnode_update(struct vnode *vp)
{
    struct vattr va;

    meta_get(vp->priv, &va);
    vp->mode = (vp->mode & S_IFMT) | va.mode;
    vp->uid = va.uid;
    vp->gid = va.gid;
}

/* Sets the location of the short entry of n (slot of dir) */
static int node_set_loc(struct fat_fs *fs, struct fat_node *n, struct fat_node *dir, uint32_t slot,
                        uint32_t nslots)
{
    int err = fat_slot_pos(fs, dir, slot, &n->ent_lba, &n->ent_off);

    if (err)
        return err;
    n->has_loc = 1;
    n->dir_first = dir->first;
    n->slot = slot;
    n->nslots = nslots;

    return 0;
}

static void node_from_entry(struct fat_node *n, const struct fat_dirent *de)
{
    n->first = fat_entry_cluster(de);
    n->size = (de->attr & FAT_ATTR_DIR) ? 0 : de->size;
    n->attr = de->attr;
    n->ntres = de->ntres;
    n->ctime_tenth = de->ctime_tenth;
    n->ctime = de->ctime;
    n->cdate = de->cdate;
    n->adate = de->adate;
    n->mtime = de->mtime;
    n->mdate = de->mdate;
}

static void node_to_entry(const struct fat_node *n, struct fat_dirent *de)
{
    de->attr = n->attr;
    de->ctime_tenth = n->ctime_tenth;
    de->ctime = n->ctime;
    de->cdate = n->cdate;
    de->adate = n->adate;
    de->cluster_hi = (uint16_t) (n->first >> 16);
    de->cluster_lo = (uint16_t) (n->first & 0xFFFF);
    de->mtime = n->mtime;
    de->mdate = n->mdate;
    de->size = (n->attr & FAT_ATTR_DIR) ? 0 : n->size;
}

/* Writes the in-memory fields of n into its directory entry (in the cache) */
static int node_flush(struct fat_fs *fs, struct fat_node *n)
{
    struct fat_dirent de;
    struct buf *b;

    if (!n->has_loc)
        return 0;
    b = bread(fs->bc, n->ent_lba);
    if (b == NULL)
        return -EIO;
    memcpy(&de, b->data + n->ent_off, sizeof(de));
    node_to_entry(n, &de);
    memcpy(b->data + n->ent_off, &de, sizeof(de));
    bdirty(fs->bc, b);
    brelse(b);

    return 0;
}

static int fat_sync_fs(struct fat_fs *fs)
{
    struct buf *b = bread(fs->bc, fs->fsinfo_sector);

    if (b != NULL) {
        if (le32(b->data) == FSI_LEAD_SIG) {
            memcpy(b->data + FSI_FREE_COUNT, &fs->free_count, 4);
            memcpy(b->data + FSI_NEXT_FREE, &fs->next_free, 4);
            bdirty(fs->bc, b);
        }
        brelse(b);
    }

    return bcache_sync(fs->bc);
}

static void node_from_found(struct fat_fs *fs, struct fat_node *n, struct fat_node *dir, struct fat_found *e)
{
    node_from_entry(n, &e->de);
    node_set_loc(fs, n, dir, e->slot, e->nslots);
}

/* Finds the entry of a directory in its parent, where its owner and mode are */
static int dir_locate(struct fat_fs *fs, struct fat_node *n)
{
    struct fat_found *e = kalloc(sizeof(*e));
    struct fat_node parent;
    struct fat_dirent de;
    uint32_t cluster;
    int err;

    if (e == NULL)
        return -ENOMEM;
    err = fat_slot_read(fs, n, 1, &de);
    if (!err) {
        cluster = fat_entry_cluster(&de);
        fat_dir_node_init(&parent, cluster ? cluster : fs->root_cluster);
        err = fat_dir_find_cluster(fs, &parent, n->first, e);
    }
    if (!err)
        node_from_found(fs, n, &parent, e);
    kfree(e);

    return err == -ENOENT ? -EIO : err;
}

/* Vnode of a directory known by its first cluster; e is its entry in dir, NULL to look for it */
static int dir_vnode(struct fat_fs *fs, uint32_t cluster, struct fat_node *dir, struct fat_found *e,
                     struct vnode **out)
{
    struct fat_node *n;
    struct vnode *vp;
    int err = 0;

    if (cluster == 0 || cluster == fs->root_cluster) {
        *out = vnode_get(fs->mnt->root);
        return 0;
    }
    vp = vnode_find(fs->mnt, cluster);
    if (vp == NULL) {
        n = kcalloc(1, sizeof(*n));
        if (n == NULL)
            return -ENOMEM;
        fat_dir_node_init(n, cluster);
        if (e != NULL)
            node_from_found(fs, n, dir, e);
        else
            err = dir_locate(fs, n);
        vp = err ? NULL : vnode_new(fs->mnt, cluster, S_IFDIR, &fat_vnode_ops, n);
        if (vp == NULL) {
            kfree(n);
            return err ? err : -ENOMEM;
        }
        vnode_update(vp);
    }
    *out = vp;

    return 0;
}

/* Vnode of an entry found in dir */
static int entry_vnode(struct fat_fs *fs, struct fat_node *dir, struct fat_found *e, struct vnode **out)
{
    struct fat_node *n;
    struct vnode *vp;
    uint32_t cluster = fat_entry_cluster(&e->de);
    int err;

    if (e->de.attr & FAT_ATTR_DIR)
        return dir_vnode(fs, cluster, dir, e, out);

    n = kcalloc(1, sizeof(*n));
    if (n == NULL)
        return -ENOMEM;
    node_from_entry(n, &e->de);
    err = node_set_loc(fs, n, dir, e->slot, e->nslots);
    if (err) {
        kfree(n);
        return err;
    }
    vp = vnode_find(fs->mnt, file_ino(n));
    if (vp != NULL) {
        kfree(n);
        *out = vp;
        return 0;
    }
    vp = vnode_new(fs->mnt, file_ino(n), S_IFREG, &fat_vnode_ops, n);
    if (vp == NULL) {
        kfree(n);
        return -ENOMEM;
    }
    vnode_update(vp);
    *out = vp;

    return 0;
}

/* ---- vnode ops ---- */

static int fat_lookup(struct vnode *dvp, const char *name, struct vnode **out)
{
    struct fat_fs *fs = vfs_fs(dvp);
    struct fat_node *dn = dvp->priv;
    struct fat_found *e;
    int err;

    if (dvp->unlinked)
        return -ENOENT;
    if (!strcmp(name, "..")) {
        struct fat_dirent de;

        if (dn->first == fs->root_cluster)
            return dir_vnode(fs, 0, NULL, NULL, out);
        err = fat_slot_read(fs, dn, 1, &de);
        if (err)
            return err == -ENOENT ? -EIO : err;
        return dir_vnode(fs, fat_entry_cluster(&de), NULL, NULL, out);
    }
    e = kalloc(sizeof(*e));
    if (e == NULL)
        return -ENOMEM;
    err = fat_dir_find(fs, dn, name, e);
    if (!err)
        err = entry_vnode(fs, dn, e, out);
    kfree(e);

    return err;
}

static void new_entry(struct fat_dirent *de, uint8_t attr, uint32_t cluster)
{
    uint16_t date, time;

    memset(de, 0, sizeof(*de));
    fat_time_of(time_now(), &date, &time);
    de->attr = attr;
    de->ctime_tenth = (uint8_t) ((time_now() & 1) * 100);
    de->ctime = de->mtime = time;
    de->cdate = de->mdate = de->adate = date;
    de->cluster_hi = (uint16_t) (cluster >> 16);
    de->cluster_lo = (uint16_t) (cluster & 0xFFFF);
}

static int add_and_get(struct fat_fs *fs, struct vnode *dvp, const char *name, struct fat_dirent *de,
                       struct vnode **out)
{
    struct fat_node *dn = dvp->priv;
    struct fat_found *e = kalloc(sizeof(*e));
    uint32_t slot, nslots;
    int err;

    if (e == NULL)
        return -ENOMEM;
    err = fat_dir_add(fs, dn, name, de, &slot, &nslots);
    if (!err && out != NULL) {
        e->de = *de;
        e->slot = slot;
        e->nslots = nslots;
        err = entry_vnode(fs, dn, e, out);
    }
    kfree(e);

    return err;
}

static int fat_create(struct vnode *dvp, const char *name, mode_t mode, struct vnode **out)
{
    struct fat_fs *fs = vfs_fs(dvp);
    struct fat_dirent de;
    struct vattr va;
    int err;

    vfs_new_attr(dvp, S_IFREG | mode, &va);
    new_entry(&de, FAT_ATTR_ARCHIVE | ((va.mode & S_IWUSR) ? 0 : FAT_ATTR_RO), 0);
    err = meta_set(&va, &de);
    if (!err)
        err = add_and_get(fs, dvp, name, &de, out);
    if (!err)
        ((struct fat_node *) (*out)->priv)->written = 1;

    return err;
}

static int fat_mkdir(struct vnode *dvp, const char *name, mode_t mode)
{
    struct fat_fs *fs = vfs_fs(dvp);
    struct fat_node *dn = dvp->priv, tmp;
    struct fat_dirent de, dot;
    struct vattr va;
    uint32_t cluster;
    int err;

    new_entry(&de, FAT_ATTR_DIR, 0);
    vfs_new_attr(dvp, S_IFDIR | mode, &va);
    err = meta_set(&va, &de);
    if (err)
        return err;
    err = fat_alloc(fs, 0, 1, &cluster);
    if (err)
        return err;
    fat_dir_node_init(&tmp, cluster);
    new_entry(&dot, FAT_ATTR_DIR, cluster);
    memset(dot.name, ' ', 11);
    dot.name[0] = '.';
    err = fat_slot_write(fs, &tmp, 0, &dot);
    dot.name[1] = '.';
    dot.cluster_hi = dot.cluster_lo = 0;
    if (dn->first != fs->root_cluster) {
        dot.cluster_hi = (uint16_t) (dn->first >> 16);
        dot.cluster_lo = (uint16_t) (dn->first & 0xFFFF);
    }
    if (!err)
        err = fat_slot_write(fs, &tmp, 1, &dot);
    de.cluster_hi = (uint16_t) (cluster >> 16);
    de.cluster_lo = (uint16_t) (cluster & 0xFFFF);
    if (!err)
        err = add_and_get(fs, dvp, name, &de, NULL);
    if (err)
        fat_free_chain(fs, cluster);
    fat_sync_fs(fs);

    return err;
}

/* Removes the directory entry of vp: the vnode lives on until its last reference */
static int remove_entry(struct fat_fs *fs, struct vnode *vp)
{
    struct fat_node *n = vp->priv, dir;
    int err;

    if (!n->has_loc)
        return -EIO;
    fat_dir_node_init(&dir, n->dir_first);
    err = fat_dir_remove(fs, &dir, n->slot, n->nslots);
    if (err)
        return err;
    n->has_loc = 0;
    vnode_unhash(vp);

    return 0;
}

static int fat_unlink(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct fat_fs *fs = vfs_fs(dvp);
    int err;

    (void) name;
    err = remove_entry(fs, vp);
    fat_sync_fs(fs);

    return err;
}

static int fat_rmdir(struct vnode *dvp, const char *name, struct vnode *vp)
{
    struct fat_fs *fs = vfs_fs(dvp);
    int err;

    (void) name;
    err = fat_dir_empty(fs, vp->priv);
    if (err < 0)
        return err;
    if (err == 0)
        return -ENOTEMPTY;
    err = remove_entry(fs, vp);
    fat_sync_fs(fs);

    return err;
}

static int fat_rename(struct vnode *odvp, const char *oname, struct vnode *vp,
                      struct vnode *ndvp, const char *nname, struct vnode *target)
{
    struct fat_fs *fs = vfs_fs(odvp);
    struct fat_node *n = vp->priv, *nd = ndvp->priv;
    struct fat_node old_dir;
    uint32_t old_slot = n->slot, old_nslots = n->nslots, slot, nslots;
    struct fat_dirent de;
    int err;

    if (!n->has_loc)
        return -EIO;
    err = node_flush(fs, n);
    if (err)
        return err;
    fat_dir_node_init(&old_dir, n->dir_first);
    err = fat_slot_read(fs, &old_dir, old_slot, &de);
    if (err)
        return err;

    if (target != NULL && target != vp) {
        if (S_ISDIR(target->mode)) {
            err = fat_dir_empty(fs, target->priv);
            if (err <= 0)
                return err < 0 ? err : -ENOTEMPTY;
        }
        err = remove_entry(fs, target);
        if (err)
            return err;
    }

    if (target == vp) {
        /* Same file under another case: the old entry goes first */
        err = fat_dir_remove(fs, &old_dir, old_slot, old_nslots);
        if (!err)
            err = fat_dir_add(fs, nd, nname, &de, &slot, &nslots);
        if (err) {
            fat_dir_add(fs, nd, oname, &de, &slot, &nslots);
            node_set_loc(fs, n, nd, slot, nslots);
            fat_sync_fs(fs);
            return err;
        }
    } else {
        err = fat_dir_add(fs, nd, nname, &de, &slot, &nslots);
        if (err)
            return err;
        err = fat_dir_remove(fs, &old_dir, old_slot, old_nslots);
        if (err)
            return err;
    }
    err = node_set_loc(fs, n, nd, slot, nslots);
    n->ntres = de.ntres;
    if (!err && S_ISDIR(vp->mode) && old_dir.first != nd->first) {
        /* ".." follows the move (0 stands for the root) */
        struct fat_dirent dotdot;

        err = fat_slot_read(fs, n, 1, &dotdot);
        if (!err) {
            uint32_t parent = nd->first == fs->root_cluster ? 0 : nd->first;

            dotdot.cluster_hi = (uint16_t) (parent >> 16);
            dotdot.cluster_lo = (uint16_t) (parent & 0xFFFF);
            err = fat_slot_write(fs, n, 1, &dotdot);
        }
    }
    if (!S_ISDIR(vp->mode))
        vnode_rehash(vp, file_ino(n));
    fat_sync_fs(fs);

    return err;
}

static ssize_t fat_read(struct vnode *vp, struct file *f, void *buf, size_t count, off_t off)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;
    uint8_t *out = buf;
    size_t done = 0;

    (void) f;
    if ((uint32_t) off >= n->size)
        return 0;
    count = MIN(count, n->size - (uint32_t) off);
    while (done < count) {
        uint32_t pos = (uint32_t) off + (uint32_t) done;
        uint32_t c = fat_node_cluster(fs, n, pos / fs->cbytes);
        uint32_t in = pos % BLK_SECTOR;
        size_t chunk = MIN(count - done, (size_t) (BLK_SECTOR - in));
        struct buf *b;

        if (c == 0)
            break;
        b = bread(fs->bc, fat_cluster_lba(fs, c) + (pos % fs->cbytes) / BLK_SECTOR);
        if (b == NULL)
            return done ? (ssize_t) done : -EIO;
        memcpy(out + done, b->data + in, chunk);
        brelse(b);
        done += chunk;
    }
    {
        /* Access dates have a one day resolution: update them once a day */
        uint16_t date, time;

        fat_time_of(time_now(), &date, &time);
        if (n->adate != date && n->has_loc && !(vp->mnt->flags & MS_RDONLY)) {
            n->adate = date;
            node_flush(fs, n);
        }
    }

    return (ssize_t) done;
}

/* Writes size bytes (zeros if data is NULL) at pos, the chain must cover them */
static int put_data(struct fat_fs *fs, struct fat_node *n, uint32_t pos, const uint8_t *data, size_t size)
{
    size_t done = 0;

    while (done < size) {
        uint32_t p = pos + (uint32_t) done;
        uint32_t c = fat_node_cluster(fs, n, p / fs->cbytes);
        uint32_t in = p % BLK_SECTOR;
        size_t chunk = MIN(size - done, (size_t) (BLK_SECTOR - in));
        uint32_t lba;
        struct buf *b;

        if (c == 0)
            return -EIO;
        lba = fat_cluster_lba(fs, c) + (p % fs->cbytes) / BLK_SECTOR;
        b = chunk == BLK_SECTOR ? bget_zero(fs->bc, lba) : bread(fs->bc, lba);
        if (b == NULL)
            return -EIO;
        if (data != NULL)
            memcpy(b->data + in, data + done, chunk);
        else
            memset(b->data + in, 0, chunk);
        bdirty(fs->bc, b);
        brelse(b);
        done += chunk;
    }

    return 0;
}

static ssize_t fat_write(struct vnode *vp, struct file *f, const void *buf, size_t count, off_t off)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;
    uint32_t pos = (uint32_t) off, end = pos + (uint32_t) count;
    int err;

    (void) f;
    if (count == 0)
        return 0;
    if (end > n->size) {
        err = fat_node_reserve(fs, n, end);
        if (err == -ENOSPC) {
            /* Write what fits */
            uint32_t have = n->first ? (n->chain_len + fs->free_count) * fs->cbytes
                                     : fs->free_count * fs->cbytes;

            if (have <= pos)
                return -ENOSPC;
            end = MIN(end, have);
            count = end - pos;
            err = fat_node_reserve(fs, n, end);
        }
        if (err)
            return err;
    }
    if (pos > n->size) {
        err = put_data(fs, n, n->size, NULL, pos - n->size);
        if (err)
            return err;
    }
    err = put_data(fs, n, pos, buf, count);
    if (err)
        return err;
    if (end > n->size)
        n->size = end;
    node_touch(n, 1);
    n->attr |= FAT_ATTR_ARCHIVE;
    n->written = 1;
    node_flush(fs, n);

    return (ssize_t) count;
}

static int fat_truncate(struct vnode *vp, off_t length)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;
    uint32_t len = (uint32_t) length;
    int err;

    if (length < 0)
        return -EINVAL;
    if (len > n->size) {
        err = fat_node_reserve(fs, n, len);
        if (!err)
            err = put_data(fs, n, n->size, NULL, len - n->size);
    } else {
        err = fat_node_shrink(fs, n, (len + fs->cbytes - 1) / fs->cbytes);
    }
    if (err)
        return err;
    n->size = len;
    node_touch(n, 1);
    n->written = 1;

    return node_flush(fs, n);
}

struct readdir_ctx {
    struct vnode *dvp;
    off_t *pos;
    filldir_t fill;
    void *ctx;
    char *name;
};

static int readdir_fn(struct fat_fs *fs, struct fat_found *e, void *ctx)
{
    struct readdir_ctx *c = ctx;
    struct fat_node *dn = c->dvp->priv;
    uint32_t ino, lba, off;
    unsigned char type;

    if (e->de.attr & FAT_ATTR_DIR) {
        ino = fat_entry_cluster(&e->de);
        if (ino == 0)
            ino = fs->root_cluster;
        type = DT_DIR;
    } else {
        if (fat_slot_pos(fs, dn, e->slot, &lba, &off))
            return 1;
        ino = FAT_FILE_INO | (lba * (BLK_SECTOR / FAT_SLOT_SIZE) + off / FAT_SLOT_SIZE);
        type = DT_REG;
    }
    fat_utf16_to_name(e->name, e->name_len, c->name, 3 * FAT_LFN_MAX + 1);
    if (c->fill(c->ctx, c->name, ino, type, (off_t) e->slot + 3))
        return 1;
    *c->pos = (off_t) e->slot + 3;

    return 0;
}

static int fat_readdir(struct vnode *dvp, off_t *pos, filldir_t fill, void *ctx)
{
    struct fat_fs *fs = vfs_fs(dvp);
    struct readdir_ctx c = { dvp, pos, fill, ctx, NULL };
    int err;

    if (dvp->unlinked || *pos < 2)
        return 0;
    c.name = kalloc(3 * FAT_LFN_MAX + 1);
    if (c.name == NULL)
        return -ENOMEM;
    err = fat_dir_scan(fs, dvp->priv, (uint32_t) (*pos - 2), 0, readdir_fn, &c);
    kfree(c.name);

    return err < 0 ? err : 0;
}

static int fat_getattr(struct vnode *vp, struct stat *st)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;
    uint32_t clusters;

    st->st_nlink = (n->attr & FAT_ATTR_DIR) ? 2 : 1;
    st->st_blksize = 4096;
    if (n->attr & FAT_ATTR_DIR) {
        clusters = 0;
        for (uint32_t c = n->first, guard = 0; fat_valid_cluster(fs, c) && guard < fs->nclusters; guard++) {
            uint32_t next = fat_get(fs, c);

            clusters++;
            if (FAT_IS_EOC(next))
                break;
            c = next;
        }
        st->st_size = (off_t) (clusters * fs->cbytes);
    } else {
        st->st_size = (off_t) n->size;
        clusters = (n->size + fs->cbytes - 1) / fs->cbytes;
    }
    st->st_blocks = (long) (clusters * fs->spc);
    st->st_mtime = (__b_time_t) fat_unix_time(n->mdate, n->mtime);
    st->st_atime = (__b_time_t) fat_unix_time(n->adate, 0);
    st->st_ctime = has_meta(n->ctime_tenth) ? st->st_mtime : (__b_time_t) fat_unix_time(n->cdate, n->ctime);
    if (st->st_mtime == 0)
        st->st_mtime = st->st_ctime;
    if (st->st_atime == 0)
        st->st_atime = st->st_mtime;

    return 0;
}

static int fat_setattr(struct vnode *vp, const struct vattr *va)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;
    uint16_t date, time;

    if (va->mask & (VA_MODE | VA_OWNER)) {
        struct vattr now = { .mode = (va->mask & VA_MODE) ? va->mode : vp->mode & 07777,
                             .uid = (va->mask & VA_OWNER) ? va->uid : vp->uid,
                             .gid = (va->mask & VA_OWNER) ? va->gid : vp->gid };
        struct fat_dirent de;
        int err;

        if (!n->has_loc && !vp->unlinked) {
            /* The root directory has nowhere to keep them */
            if (now.mode != (vp->mode & 07777) || now.uid != vp->uid || now.gid != vp->gid)
                return -EPERM;
            return 0;
        }
        err = meta_set(&now, &de);
        if (err)
            return err;
        n->ctime_tenth = de.ctime_tenth;
        n->ctime = de.ctime;
        n->cdate = de.cdate;
        if (!(n->attr & FAT_ATTR_DIR)) {
            if (now.mode & S_IWUSR)
                n->attr &= (uint8_t) ~FAT_ATTR_RO;
            else
                n->attr |= FAT_ATTR_RO;
        }
        vnode_update(vp);
    }
    if (va->mask & VA_ATIME) {
        fat_time_of(va->atime, &date, &time);
        n->adate = date;
    }
    if (va->mask & VA_MTIME) {
        fat_time_of(va->mtime, &date, &time);
        n->mdate = date;
        n->mtime = time;
    }
    node_flush(fs, n);

    return fat_sync_fs(fs);
}

static int fat_fsync(struct vnode *vp)
{
    struct fat_node *n = vp->priv;

    n->written = 0;
    return fat_sync_fs(vfs_fs(vp));
}

static void fat_close(struct vnode *vp, struct file *f)
{
    struct fat_node *n = vp->priv;

    (void) f;
    if (n->written) {
        n->written = 0;
        fat_sync_fs(vfs_fs(vp));
    }
}

static void fat_inactive(struct vnode *vp)
{
    struct fat_fs *fs = vfs_fs(vp);
    struct fat_node *n = vp->priv;

    /* Unlinked while open: the clusters go now */
    if (vp->unlinked && n->first != 0) {
        fat_free_chain(fs, n->first);
        fat_sync_fs(fs);
    }
    kfree(n);
}

static const struct vnode_ops fat_vnode_ops = {
    .lookup = fat_lookup,
    .create = fat_create,
    .mkdir = fat_mkdir,
    .unlink = fat_unlink,
    .rmdir = fat_rmdir,
    .rename = fat_rename,
    .read = fat_read,
    .write = fat_write,
    .truncate = fat_truncate,
    .cache_pages = 1,
    .readdir = fat_readdir,
    .getattr = fat_getattr,
    .setattr = fat_setattr,
    .close = fat_close,
    .fsync = fat_fsync,
    .inactive = fat_inactive,
};

/* ---- mount ---- */

/* Sectors of the first FAT also go to the other copies */
static int fat_writeback(void *ctx, uint32_t lba, uint32_t count, const void *data)
{
    struct fat_fs *fs = ctx;
    int err = blk_write(fs->dev, lba, count, data);
    uint32_t start = MAX(lba, fs->fat_start), end = MIN(lba + count, fs->fat_start + fs->fat_size);

    for (uint32_t k = 1; start < end && k < fs->nfats; k++)
        if (blk_write(fs->dev, start + k * fs->fat_size, end - start,
                      (const uint8_t *) data + (start - lba) * BLK_SECTOR))
            err = -EIO;

    return err;
}

static int fat32_statvfs(struct mount *m, struct statvfs *st)
{
    struct fat_fs *fs = m->priv;

    st->f_bsize = st->f_frsize = fs->cbytes;
    st->f_blocks = fs->nclusters;
    st->f_bfree = st->f_bavail = fs->free_count;
    st->f_files = fs->nclusters;
    st->f_ffree = st->f_favail = fs->free_count;
    st->f_namemax = FAT_LFN_MAX;

    return 0;
}

static int fat32_sync(struct mount *m)
{
    return fat_sync_fs(m->priv);
}

static void fat32_unmount(struct mount *m)
{
    struct fat_fs *fs = m->priv;

    fat_sync_fs(fs);
    bcache_destroy(fs->bc);
    fs->dev->mounted = 0;
    kfree(fs);
}

static const struct fs_ops fat_fs_ops = {
    .statvfs = fat32_statvfs,
    .sync = fat32_sync,
    .unmount = fat32_unmount,
};

static int fat32_mount(struct mount *m, const char *source, const void *data)
{
    struct blk_device *dev = blk_find(source);
    struct fat_fs *fs;
    struct fat_node *root;
    uint8_t *bs;
    uint32_t total;
    int err = -EINVAL;

    (void) data;
    if (dev == NULL)
        return -ENODEV;
    if (dev->mounted)
        return -EBUSY;
    fs = kcalloc(1, sizeof(*fs));
    bs = kalloc(BLK_SECTOR);
    root = kcalloc(1, sizeof(*root));
    if (fs == NULL || bs == NULL || root == NULL) {
        err = -ENOMEM;
        goto fail;
    }
    if (blk_read(dev, 0, 1, bs)) {
        err = -EIO;
        goto fail;
    }
    fs->dev = dev;
    fs->mnt = m;
    fs->spc = bs[BPB_SEC_PER_CLUS];
    fs->fat_start = le16(bs + BPB_RESERVED);
    fs->nfats = bs[BPB_NUM_FATS];
    fs->fat_size = le32(bs + BPB_FAT32_SIZE);
    fs->root_cluster = le32(bs + BPB_ROOT_CLUSTER);
    fs->fsinfo_sector = le16(bs + BPB_FSINFO);
    total = le16(bs + BPB_TOTAL16) ? le16(bs + BPB_TOTAL16) : le32(bs + BPB_TOTAL32);
    /* FAT32 only: 512-byte sectors, no fixed root directory, 32-bit FAT */
    if (bs[510] != 0x55 || bs[511] != 0xAA || le16(bs + BPB_BYTES_PER_SEC) != BLK_SECTOR ||
        fs->spc == 0 || (fs->spc & (fs->spc - 1)) || le16(bs + BPB_ROOT_ENTRIES) != 0 ||
        le16(bs + BPB_FAT16_SIZE) != 0 || fs->fat_size == 0 || fs->nfats == 0)
        goto fail;
    fs->cbytes = fs->spc * BLK_SECTOR;
    fs->data_start = fs->fat_start + fs->nfats * fs->fat_size;
    if (total <= fs->data_start || total > dev->sectors)
        goto fail;
    fs->nclusters = (total - fs->data_start) / fs->spc;
    if (fs->nclusters > fs->fat_size * (BLK_SECTOR / 4) - 2)
        fs->nclusters = fs->fat_size * (BLK_SECTOR / 4) - 2;
    if (!fat_valid_cluster(fs, fs->root_cluster))
        goto fail;

    fs->bc = bcache_create(dev, FAT_CACHE_SECTORS, BLK_SECTOR);
    if (fs->bc == NULL) {
        err = -ENOMEM;
        goto fail;
    }
    fs->bc->write = fat_writeback;
    fs->bc->write_ctx = fs;
    fs->next_free = 2;
    if (fs->fsinfo_sector != 0 && !blk_read(dev, fs->fsinfo_sector, 1, bs) &&
        le32(bs) == FSI_LEAD_SIG && le32(bs + 0x1E4) == FSI_STRUC_SIG &&
        fat_valid_cluster(fs, le32(bs + FSI_NEXT_FREE)))
        fs->next_free = le32(bs + FSI_NEXT_FREE);
    /* Counted rather than trusted, the FSInfo hint may be stale */
    fs->free_count = fat_count_free(fs);

    fat_dir_node_init(root, fs->root_cluster);
    m->root = vnode_new(m, fs->root_cluster, S_IFDIR | 0755, &fat_vnode_ops, root);
    if (m->root == NULL) {
        bcache_destroy(fs->bc);
        err = -ENOMEM;
        goto fail;
    }
    m->ops = &fat_fs_ops;
    m->priv = fs;
    m->dev = dev->rdev;
    dev->mounted = 1;
    kfree(bs);

    return 0;

fail:
    kfree(fs);
    kfree(bs);
    kfree(root);

    return err;
}

const struct fs_type fat32_fs_type = {
    .name = "fat32",
    .mount = fat32_mount,
};
