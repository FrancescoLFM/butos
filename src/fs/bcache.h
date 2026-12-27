#ifndef FS_BCACHE_H
#define FS_BCACHE_H

#include <include/def.h>
#include <fs/blk.h>

/*
 * Write-back cache of the blocks of a device, of any size from a sector to 4 KiB,
 * always the same for a cache (LRU, hashed by block number: the lba of the
 * functions counts blocks). Buffers are referenced while in use (bread/bget ... brelse), so
 * they can't be recycled under the caller. Dirty buffers reach the disk on
 * bcache_sync (in disk order, runs of consecutive blocks in one request)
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
    uint32_t size, sectors;             /* of a buffer */
    uint32_t run_max;                   /* buffers moved with one request */
    size_t nbufs;
    struct buf *bufs;
    struct buf **hash;
    struct buf *lru_head, *lru_tail;   /* most / least recently used */
    size_t ndirty;
    bcache_write_fn write;
    void *write_ctx;
    uint8_t *bounce;
};

struct bcache *bcache_create(struct blk_device *dev, size_t nbufs, uint32_t size);
void bcache_destroy(struct bcache *c);
/* Block lba read from the disk if needed, NULL on I/O error */
struct buf *bread(struct bcache *c, uint32_t lba);
/* Block lba without reading it: zero-filled unless already cached (for full overwrites) */
struct buf *bget_zero(struct bcache *c, uint32_t lba);
/* Whether block lba is in the cache */
int bcached(struct bcache *c, uint32_t lba);
/* The blocks from lba on will be read soon: brings the first ones, 64 KiB at most, with
   one request, up to one that is there already */
void bprefetch(struct bcache *c, uint32_t lba, uint32_t count);
void bdirty(struct bcache *c, struct buf *b);
void brelse(struct buf *b);
/* Writes every dirty buffer: 0 or -EIO */
int bcache_sync(struct bcache *c);

#endif
