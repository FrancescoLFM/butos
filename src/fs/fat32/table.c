#include <fs/fat32/fat32.h>
#include <libs/string.h>
#include <butos/errno.h>

uint32_t fat_cluster_lba(struct fat_fs *fs, uint32_t cluster)
{
    return fs->data_start + (cluster - 2) * fs->spc;
}

int fat_valid_cluster(struct fat_fs *fs, uint32_t cluster)
{
    return cluster >= 2 && cluster < fs->nclusters + 2;
}

uint32_t fat_get(struct fat_fs *fs, uint32_t cluster)
{
    uint32_t byte = cluster * 4;
    struct buf *b;
    uint32_t v;

    if (!fat_valid_cluster(fs, cluster))
        return FAT_BAD;
    b = bread(fs->bc, fs->fat_start + byte / BLK_SECTOR);
    if (b == NULL)
        return FAT_BAD;
    memcpy(&v, b->data + byte % BLK_SECTOR, 4);
    brelse(b);

    return v & FAT_MASK;
}

int fat_set(struct fat_fs *fs, uint32_t cluster, uint32_t value)
{
    uint32_t byte = cluster * 4;
    struct buf *b;
    uint32_t v;

    if (!fat_valid_cluster(fs, cluster))
        return -EIO;
    b = bread(fs->bc, fs->fat_start + byte / BLK_SECTOR);
    if (b == NULL)
        return -EIO;
    memcpy(&v, b->data + byte % BLK_SECTOR, 4);
    /* The top 4 bits are reserved and kept */
    v = (v & ~FAT_MASK) | (value & FAT_MASK);
    memcpy(b->data + byte % BLK_SECTOR, &v, 4);
    bdirty(fs->bc, b);
    brelse(b);

    return 0;
}

int fat_alloc(struct fat_fs *fs, uint32_t prev, int zero, uint32_t *out)
{
    uint32_t start = fat_valid_cluster(fs, fs->next_free) ? fs->next_free : 2;
    uint32_t cluster = 0;

    if (fs->free_count == 0)
        return -ENOSPC;
    for (uint32_t i = 0; i < fs->nclusters; i++) {
        uint32_t c = 2 + (start - 2 + i) % fs->nclusters;
        uint32_t v = fat_get(fs, c);

        if (v == 0) {
            cluster = c;
            break;
        }
    }
    if (cluster == 0) {
        fs->free_count = 0;
        return -ENOSPC;
    }
    if (fat_set(fs, cluster, FAT_EOC))
        return -EIO;
    if (prev != 0 && fat_set(fs, prev, cluster)) {
        fat_set(fs, cluster, 0);
        return -EIO;
    }
    fs->free_count--;
    fs->next_free = cluster + 1 < fs->nclusters + 2 ? cluster + 1 : 2;
    if (zero) {
        uint32_t lba = fat_cluster_lba(fs, cluster);

        for (uint32_t s = 0; s < fs->spc; s++) {
            struct buf *b = bget_zero(fs->bc, lba + s);

            if (b == NULL)
                return -EIO;
            memset(b->data, 0, BLK_SECTOR);
            bdirty(fs->bc, b);
            brelse(b);
        }
    }
    *out = cluster;

    return 0;
}

void fat_free_chain(struct fat_fs *fs, uint32_t first)
{
    uint32_t c = first;

    for (uint32_t guard = 0; fat_valid_cluster(fs, c) && guard < fs->nclusters; guard++) {
        uint32_t next = fat_get(fs, c);

        if (next == 0 || fat_set(fs, c, 0))
            break;
        fs->free_count++;
        if (c < fs->next_free)
            fs->next_free = c;
        if (FAT_IS_EOC(next))
            break;
        c = next;
    }
}

uint32_t fat_count_free(struct fat_fs *fs)
{
    uint32_t count = 0, last = fs->nclusters + 2;

    for (uint32_t sector = 0; sector * 128 < last; sector++) {
        struct buf *b = bread(fs->bc, fs->fat_start + sector);
        uint32_t *e;

        if (b == NULL)
            break;
        e = (uint32_t *) b->data;
        for (uint32_t i = 0; i < 128; i++) {
            uint32_t c = sector * 128 + i;

            if (c >= 2 && c < last && (e[i] & FAT_MASK) == 0)
                count++;
        }
        brelse(b);
    }

    return count;
}

void fat_node_forget_chain(struct fat_node *n)
{
    n->hint_idx = n->hint_clu = 0;
    n->chain_len = n->chain_last = 0;
}

uint32_t fat_node_cluster(struct fat_fs *fs, struct fat_node *n, uint32_t index)
{
    uint32_t idx = 0, c = n->first;

    if (!fat_valid_cluster(fs, n->first))
        return 0;
    if (n->hint_clu != 0 && index >= n->hint_idx) {
        idx = n->hint_idx;
        c = n->hint_clu;
    }
    while (idx < index) {
        uint32_t next = fat_get(fs, c);

        if (FAT_IS_EOC(next) || !fat_valid_cluster(fs, next))
            return 0;
        c = next;
        idx++;
    }
    n->hint_idx = idx;
    n->hint_clu = c;

    return c;
}

/* Fills chain_len / chain_last if unknown */
static int chain_measure(struct fat_fs *fs, struct fat_node *n)
{
    uint32_t c = n->first, len = 1;

    if (n->chain_len != 0 || n->first == 0)
        return 0;
    if (n->hint_clu != 0) {
        c = n->hint_clu;
        len = n->hint_idx + 1;
    }
    for (;;) {
        uint32_t next = fat_get(fs, c);

        if (next == FAT_BAD)
            return -EIO;
        if (FAT_IS_EOC(next) || !fat_valid_cluster(fs, next) || len > fs->nclusters)
            break;
        c = next;
        len++;
    }
    n->chain_len = len;
    n->chain_last = c;

    return 0;
}

int fat_node_reserve(struct fat_fs *fs, struct fat_node *n, uint32_t bytes)
{
    uint32_t needed = (bytes + fs->cbytes - 1) / fs->cbytes;     /* bytes < 2 GiB */
    uint32_t old_len, old_last;
    int err;

    err = chain_measure(fs, n);
    if (err)
        return err;
    old_len = n->first ? n->chain_len : 0;
    old_last = n->chain_last;
    if (needed <= old_len)
        return 0;
    if (needed - old_len > fs->free_count)
        return -ENOSPC;
    while ((n->first ? n->chain_len : 0) < needed) {
        uint32_t c;

        err = fat_alloc(fs, n->first ? n->chain_last : 0, 1, &c);
        if (err)
            break;
        if (n->first == 0) {
            n->first = c;
            n->chain_len = 1;
        } else {
            n->chain_len++;
        }
        n->chain_last = c;
    }
    if (err) {
        /* Give back what this call took */
        if (old_len == 0) {
            if (n->first)
                fat_free_chain(fs, n->first);
            n->first = 0;
            fat_node_forget_chain(n);
        } else {
            fat_node_shrink(fs, n, old_len);
            n->chain_last = old_last;
        }
        return err;
    }

    return 0;
}

int fat_node_shrink(struct fat_fs *fs, struct fat_node *n, uint32_t keep)
{
    uint32_t c, next;

    if (n->first == 0)
        return 0;
    if (keep == 0) {
        fat_free_chain(fs, n->first);
        n->first = 0;
        fat_node_forget_chain(n);
        return 0;
    }
    c = fat_node_cluster(fs, n, keep - 1);
    if (c == 0)
        return 0;
    next = fat_get(fs, c);
    if (next == FAT_BAD)
        return -EIO;
    if (!FAT_IS_EOC(next)) {
        if (fat_set(fs, c, FAT_EOC))
            return -EIO;
        fat_free_chain(fs, next);
    }
    n->chain_len = keep;
    n->chain_last = c;

    return 0;
}

int fat_slot_pos(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, uint32_t *lba, uint32_t *off)
{
    uint32_t per_cluster = fs->cbytes / FAT_SLOT_SIZE;
    uint32_t c = fat_node_cluster(fs, dir, slot / per_cluster);
    uint32_t byte = (slot % per_cluster) * FAT_SLOT_SIZE;

    if (c == 0)
        return -ENOENT;
    *lba = fat_cluster_lba(fs, c) + byte / BLK_SECTOR;
    *off = byte % BLK_SECTOR;

    return 0;
}
