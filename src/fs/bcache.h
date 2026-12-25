#ifndef FS_BCACHE_H
#define FS_BCACHE_H

#include <include/def.h>
#include <fs/blk.h>

/*
 * Write-back cache of 512-byte sectors of a block device (LRU, hashed by
 * sector). Buffers are referenced while in use (bread/bget ... brelse), so
 * they can't be recycled under the caller. Dirty buffers reach the disk on
 * bcache_sync (in sector order, runs of consecutive sectors in one request)
 * or when the cache needs room.
 */

struct buf {
    uint32_t lba;
    int refcount;
    int valid;
    int dirty;
    uint8_t *data;
    struct buf *hash_next;
    struct buf *lru_prev, *lru_next;
};

/* Writes count sectors at lba (a filesystem can mirror some of them, like the FATs) */
typedef int (*bcache_write_fn)(void *ctx, uint32_t lba, uint32_t count, const void *data);

struct bcache {
    struct blk_device *dev;
    size_t nbufs;
    struct buf *bufs;
    struct buf **hash;
    struct buf *lru_head, *lru_tail;   /* most / least recently used */
    size_t ndirty;
    bcache_write_fn write;
    void *write_ctx;
    uint8_t *bounce;
};

struct bcache *bcache_create(struct blk_device *dev, size_t nbufs);
void bcache_destroy(struct bcache *c);
/* Sector lba read from the disk if needed, NULL on I/O error */
struct buf *bread(struct bcache *c, uint32_t lba);
/* Sector lba without reading it: zero-filled unless already cached (for full overwrites) */
struct buf *bget_zero(struct bcache *c, uint32_t lba);
void bdirty(struct bcache *c, struct buf *b);
void brelse(struct buf *b);
/* Writes every dirty buffer: 0 or -EIO */
int bcache_sync(struct bcache *c);

#endif
