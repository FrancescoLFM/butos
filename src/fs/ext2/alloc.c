/* ext2: bitmaps of the blocks and of the inodes */

#include <fs/ext2/ext2.h>
#include <proc/proc.h>
#include <butos/errno.h>

/* First clear bit from start on, end if there is none */
static uint32_t find_clear(const uint8_t *map, uint32_t start, uint32_t end)
{
    uint32_t i = start;

    while (i < end) {
        if (i % 8 == 0 && map[i / 8] == 0xFF)
            i += 8;
        else if (map[i / 8] & (1u << (i % 8)))
            i++;
        else
            return i;
    }

    return end;
}

static uint32_t group_blocks(struct ext2_fs *fs, uint32_t g)
{
    uint32_t first = fs->sb.s_first_data_block + g * fs->sb.s_blocks_per_group;

    return MIN(fs->sb.s_blocks_per_group, fs->sb.s_blocks_count - first);
}

/* Takes a clear bit of a bitmap in [start, end): 0, -ENOSPC or -EIO */
static int take(struct ext2_fs *fs, uint32_t bitmap, uint32_t start, uint32_t end, uint32_t *bit)
{
    struct buf *b;

    if (start >= end)
        return -ENOSPC;
    b = bread(fs->bc, bitmap);
    if (b == NULL)
        return -EIO;
    *bit = find_clear(b->data, start, end);
    if (*bit < end) {
        b->data[*bit / 8] |= (uint8_t) (1u << (*bit % 8));
        bdirty(fs->bc, b);
    }
    brelse(b);

    return *bit < end ? 0 : -ENOSPC;
}

/* Returns whether it was set */
static int clear(struct ext2_fs *fs, uint32_t bitmap, uint32_t bit)
{
    struct buf *b = bread(fs->bc, bitmap);
    int set;

    if (b == NULL)
        return 0;
    set = (b->data[bit / 8] >> (bit % 8)) & 1;
    b->data[bit / 8] &= (uint8_t) ~(1u << (bit % 8));
    bdirty(fs->bc, b);
    brelse(b);

    return set;
}

int ext2_block_alloc(struct ext2_fs *fs, uint32_t goal, uint32_t *out)
{
    uint32_t first = fs->sb.s_first_data_block, per = fs->sb.s_blocks_per_group;
    uint32_t start, g, bit;

    if (fs->sb.s_free_blocks_count == 0 || (fs->sb.s_free_blocks_count <= fs->sb.s_r_blocks_count && !is_root()))
        return -ENOSPC;
    if (goal < first || goal >= fs->sb.s_blocks_count)
        goal = first;
    g = (goal - first) / per;
    start = (goal - first) % per;
    /* The first group twice: after the goal, and at the end before it */
    for (uint32_t i = 0; i <= fs->ngroups; i++, g = (g + 1) % fs->ngroups, start = 0) {
        struct ext2_group *gd = &fs->groups[g];
        int err;

        if (gd->bg_free_blocks_count == 0)
            continue;
        err = take(fs, gd->bg_block_bitmap, start, group_blocks(fs, g), &bit);
        if (err == -ENOSPC)
            continue;
        if (err)
            return err;
        gd->bg_free_blocks_count--;
        fs->sb.s_free_blocks_count--;
        fs->super_dirty = 1;
        *out = first + g * per + bit;
        return 0;
    }

    return ext2_corrupt(fs, "the free blocks aren't in the bitmaps", 0);
}

void ext2_block_free(struct ext2_fs *fs, uint32_t block)
{
    uint32_t first = fs->sb.s_first_data_block, per = fs->sb.s_blocks_per_group, g;

    if (block <= first || block >= fs->sb.s_blocks_count) {
        ext2_corrupt(fs, "freeing a block that doesn't exist", block);
        return;
    }
    g = (block - first) / per;
    if (!clear(fs, fs->groups[g].bg_block_bitmap, (block - first) % per)) {
        ext2_corrupt(fs, "freeing a free block", block);
        return;
    }
    fs->groups[g].bg_free_blocks_count++;
    fs->sb.s_free_blocks_count++;
    fs->super_dirty = 1;
}

/* Directories go apart from each other, where there is most room for what will be in them */
static uint32_t dir_group(struct ext2_fs *fs)
{
    uint32_t best = 0, score = 0;

    for (uint32_t g = 0; g < fs->ngroups; g++) {
        const struct ext2_group *gd = &fs->groups[g];
        uint32_t s = gd->bg_free_inodes_count ? gd->bg_free_blocks_count / (gd->bg_used_dirs_count / 16 + 1u) + 1 : 0;

        if (s > score) {
            score = s;
            best = g;
        }
    }

    return best;
}

int ext2_inode_alloc(struct ext2_fs *fs, uint32_t group, int dir, uint32_t *out)
{
    uint32_t per = fs->sb.s_inodes_per_group, bit;
    uint32_t g = dir ? dir_group(fs) : group;

    if (fs->sb.s_free_inodes_count == 0)
        return -ENOSPC;
    for (uint32_t i = 0; i < fs->ngroups; i++, g = (g + 1) % fs->ngroups) {
        struct ext2_group *gd = &fs->groups[g];
        int err;

        if (gd->bg_free_inodes_count == 0)
            continue;
        err = take(fs, gd->bg_inode_bitmap, g == 0 ? fs->first_ino - 1 : 0, per, &bit);
        if (err == -ENOSPC)
            continue;
        if (err)
            return err;
        gd->bg_free_inodes_count--;
        if (dir)
            gd->bg_used_dirs_count++;
        fs->sb.s_free_inodes_count--;
        fs->super_dirty = 1;
        *out = g * per + bit + 1;
        return 0;
    }

    return ext2_corrupt(fs, "the free inodes aren't in the bitmaps", 0);
}

void ext2_inode_free(struct ext2_fs *fs, uint32_t ino, int dir)
{
    uint32_t per = fs->sb.s_inodes_per_group, g = (ino - 1) / per;

    if (!clear(fs, fs->groups[g].bg_inode_bitmap, (ino - 1) % per)) {
        ext2_corrupt(fs, "freeing a free inode", ino);
        return;
    }
    fs->groups[g].bg_free_inodes_count++;
    if (dir)
        fs->groups[g].bg_used_dirs_count--;
    fs->sb.s_free_inodes_count++;
    fs->super_dirty = 1;
}
