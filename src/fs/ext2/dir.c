/*
 * ext2 directories: blocks of entries, each with the distance of the next one.
 * An entry never crosses a block, and the free room is at the end of the entries
 * or in those with inode 0.
 */

#include <fs/ext2/ext2.h>
#include <arch/pit.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>

static struct ext2_dirent *entry_at(struct buf *b, uint32_t off)
{
    return (struct ext2_dirent *) (void *) (b->data + off);
}

static int entry_ok(struct ext2_fs *fs, struct ext2_node *dir, struct buf *b, uint32_t off)
{
    const struct ext2_dirent *d = entry_at(b, off);

    if (d->rec_len % 4 == 0 && d->rec_len >= EXT2_DIRENT_SIZE(d->name_len) && d->rec_len <= fs->bsize - off &&
        d->inode <= fs->sb.s_inodes_count)
        return 1;
    ext2_corrupt(fs, "bad entry in directory", dir->ino);

    return 0;
}

static uint8_t file_type(struct ext2_fs *fs, mode_t mode)
{
    if (!(fs->sb.s_feature_incompat & EXT2_INCOMPAT_FILETYPE))
        return 0;
    switch (mode & S_IFMT) {
    case S_IFREG:   return 1;
    case S_IFDIR:   return 2;
    case S_IFCHR:   return 3;
    case S_IFBLK:   return 4;
    case S_IFIFO:   return 5;
    case S_IFSOCK:  return 6;
    case S_IFLNK:   return 7;
    default:        return 0;
    }
}

static const uint8_t dtypes[8] = { DT_UNKNOWN, DT_REG, DT_DIR, DT_CHR, DT_BLK, DT_FIFO, DT_SOCK, DT_LNK };

static struct buf *dir_block(struct ext2_fs *fs, struct ext2_node *dir, uint32_t index, int *err)
{
    struct buf *b;
    uint32_t block;

    *err = ext2_map(fs, dir, index, 0, &block, NULL);
    if (*err)
        return NULL;
    b = block ? bread(fs->bc, block) : NULL;
    if (b == NULL)
        *err = block ? -EIO : ext2_corrupt(fs, "hole in directory", dir->ino);

    return b;
}

int ext2_dir_find(struct ext2_fs *fs, struct ext2_node *dir, const char *name, struct ext2_slot *slot)
{
    size_t len = strlen(name);
    int err = -ENOENT;

    for (uint32_t i = 0; i < dir->raw.i_size / fs->bsize; i++) {
        struct buf *b = dir_block(fs, dir, i, &err);
        uint32_t prev = 0;

        if (b == NULL)
            return err;
        for (uint32_t off = 0; off < fs->bsize; ) {
            const struct ext2_dirent *d = entry_at(b, off);

            if (!entry_ok(fs, dir, b, off)) {
                brelse(b);
                return -EIO;
            }
            if (d->inode && d->name_len == len && !memcmp(d->name, name, len)) {
                slot->block = b->lba;
                slot->off = off;
                slot->prev = prev;
                slot->ino = d->inode;
                brelse(b);
                return 0;
            }
            prev = off;
            off += d->rec_len;
        }
        brelse(b);
        err = -ENOENT;
    }

    return err;
}

static void touch(struct ext2_fs *fs, struct ext2_node *dir)
{
    dir->raw.i_mtime = dir->raw.i_ctime = time_now();
    /* The tree of hashes, if there is one, isn't kept */
    dir->raw.i_flags &= ~(uint32_t) EXT2_INDEX_FL;
    ext2_node_flush(fs, dir);
}

static void put_entry(struct ext2_fs *fs, struct buf *b, uint32_t off, uint32_t rec_len, const char *name,
                      uint32_t ino, mode_t mode)
{
    struct ext2_dirent *d = entry_at(b, off);

    d->inode = ino;
    d->rec_len = (uint16_t) rec_len;
    d->name_len = (uint8_t) strlen(name);
    d->type = file_type(fs, mode);
    memcpy(d->name, name, d->name_len);
    bdirty(fs->bc, b);
}

int ext2_dir_add(struct ext2_fs *fs, struct ext2_node *dir, const char *name, uint32_t ino, mode_t mode)
{
    uint32_t need = EXT2_DIRENT_SIZE(strlen(name)), blocks = dir->raw.i_size / fs->bsize, block;
    int err, fresh = 0;
    struct buf *b;

    for (uint32_t i = 0; i < blocks; i++) {
        b = dir_block(fs, dir, i, &err);
        if (b == NULL)
            return err;
        for (uint32_t off = 0; off < fs->bsize; ) {
            struct ext2_dirent *d = entry_at(b, off);
            uint32_t used, len = d->rec_len;

            if (!entry_ok(fs, dir, b, off)) {
                brelse(b);
                return -EIO;
            }
            used = d->inode ? EXT2_DIRENT_SIZE(d->name_len) : 0;
            if (len - used >= need) {
                if (used)
                    d->rec_len = (uint16_t) used;
                put_entry(fs, b, off + used, len - used, name, ino, mode);
                brelse(b);
                touch(fs, dir);
                return 0;
            }
            off += len;
        }
        brelse(b);
    }

    err = ext2_map(fs, dir, blocks, 1, &block, &fresh);
    if (err) {
        ext2_shrink(fs, dir, blocks);
        return err;
    }
    b = bget_zero(fs->bc, block);
    if (b == NULL)
        return -EIO;
    memset(b->data, 0, fs->bsize);
    put_entry(fs, b, 0, fs->bsize, name, ino, mode);
    brelse(b);
    dir->raw.i_size += fs->bsize;
    touch(fs, dir);

    return 0;
}

int ext2_dir_remove(struct ext2_fs *fs, struct ext2_node *dir, const struct ext2_slot *slot)
{
    struct buf *b = bread(fs->bc, slot->block);

    if (b == NULL)
        return -EIO;
    if (slot->prev != slot->off)
        entry_at(b, slot->prev)->rec_len += entry_at(b, slot->off)->rec_len;
    entry_at(b, slot->off)->inode = 0;
    bdirty(fs->bc, b);
    brelse(b);
    touch(fs, dir);

    return 0;
}

int ext2_dir_replace(struct ext2_fs *fs, struct ext2_node *dir, const struct ext2_slot *slot, uint32_t ino, mode_t mode)
{
    struct buf *b = bread(fs->bc, slot->block);

    if (b == NULL)
        return -EIO;
    entry_at(b, slot->off)->inode = ino;
    entry_at(b, slot->off)->type = file_type(fs, mode);
    bdirty(fs->bc, b);
    brelse(b);
    touch(fs, dir);

    return 0;
}

int ext2_dir_init(struct ext2_fs *fs, struct ext2_node *dir, uint32_t parent)
{
    uint32_t block;
    int fresh = 0, err = ext2_map(fs, dir, 0, 1, &block, &fresh);
    struct buf *b;

    if (err)
        return err;
    b = bget_zero(fs->bc, block);
    if (b == NULL)
        return -EIO;
    memset(b->data, 0, fs->bsize);
    put_entry(fs, b, 0, EXT2_DIRENT_SIZE(1), ".", dir->ino, S_IFDIR);
    put_entry(fs, b, EXT2_DIRENT_SIZE(1), fs->bsize - EXT2_DIRENT_SIZE(1), "..", parent, S_IFDIR);
    brelse(b);
    dir->raw.i_size = fs->bsize;

    return 0;
}

static int is_dot(const struct ext2_dirent *d)
{
    return d->name[0] == '.' && (d->name_len == 1 || (d->name_len == 2 && d->name[1] == '.'));
}

int ext2_dir_empty(struct ext2_fs *fs, struct ext2_node *dir)
{
    int err;

    for (uint32_t i = 0; i < dir->raw.i_size / fs->bsize; i++) {
        struct buf *b = dir_block(fs, dir, i, &err);

        if (b == NULL)
            return err;
        for (uint32_t off = 0; off < fs->bsize; off += entry_at(b, off)->rec_len) {
            int ok = entry_ok(fs, dir, b, off);

            if (!ok || (entry_at(b, off)->inode && !is_dot(entry_at(b, off)))) {
                brelse(b);
                return ok ? 0 : -EIO;
            }
        }
        brelse(b);
    }

    return 1;
}

/* The position is that of the entry in the directory, plus 2 */
int ext2_dir_read(struct ext2_fs *fs, struct ext2_node *dir, off_t *pos, filldir_t fill, void *ctx)
{
    uint32_t start = (uint32_t) *pos - 2;
    char name[NAME_MAX + 1];
    int err;

    for (uint32_t i = start / fs->bsize; i < dir->raw.i_size / fs->bsize; i++) {
        struct buf *b = dir_block(fs, dir, i, &err);

        if (b == NULL)
            return err;
        /* From the beginning of the block: the entry at pos may have been removed */
        for (uint32_t off = 0; off < fs->bsize; ) {
            const struct ext2_dirent *d = entry_at(b, off);
            uint32_t at = i * fs->bsize + off;
            off_t next = (off_t) (at + d->rec_len) + 2;

            if (!entry_ok(fs, dir, b, off)) {
                brelse(b);
                return -EIO;
            }
            off += d->rec_len;
            if (at < start)
                continue;
            if (d->inode && !is_dot(d)) {
                memcpy(name, d->name, d->name_len);
                name[d->name_len] = '\0';
                if (fill(ctx, name, d->inode, dtypes[d->type & 7], next)) {
                    brelse(b);
                    return 0;
                }
            }
            *pos = next;
        }
        brelse(b);
    }

    return 0;
}
