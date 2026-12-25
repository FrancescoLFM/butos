#include <fs/bcache.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>

/* Sectors written with one request at most, and buffer data chunk size */
#define RUN_MAX         64
#define CHUNK_BUFS      64

static int default_write(void *ctx, uint32_t lba, uint32_t count, const void *data)
{
    return blk_write(ctx, lba, count, data);
}

static void lru_unlink(struct bcache *c, struct buf *b)
{
    if (b->lru_prev != NULL)
        b->lru_prev->lru_next = b->lru_next;
    else
        c->lru_head = b->lru_next;
    if (b->lru_next != NULL)
        b->lru_next->lru_prev = b->lru_prev;
    else
        c->lru_tail = b->lru_prev;
    b->lru_prev = b->lru_next = NULL;
}

static void lru_push_front(struct bcache *c, struct buf *b)
{
    b->lru_prev = NULL;
    b->lru_next = c->lru_head;
    if (c->lru_head != NULL)
        c->lru_head->lru_prev = b;
    c->lru_head = b;
    if (c->lru_tail == NULL)
        c->lru_tail = b;
}

static void hash_remove(struct bcache *c, struct buf *b)
{
    struct buf **link = &c->hash[b->lba % c->nbufs];

    for (; *link != NULL; link = &(*link)->hash_next) {
        if (*link == b) {
            *link = b->hash_next;
            break;
        }
    }
    b->hash_next = NULL;
}

struct bcache *bcache_create(struct blk_device *dev, size_t nbufs)
{
    struct bcache *c = kcalloc(1, sizeof(*c));

    if (c == NULL)
        return NULL;
    nbufs = ALIGN_UP(nbufs, CHUNK_BUFS);
    c->dev = dev;
    c->nbufs = nbufs;
    c->bufs = kcalloc(nbufs, sizeof(struct buf));
    c->hash = kcalloc(nbufs, sizeof(struct buf *));
    c->bounce = kalloc(RUN_MAX * BLK_SECTOR);
    c->write = default_write;
    c->write_ctx = dev;
    if (c->bufs == NULL || c->hash == NULL || c->bounce == NULL) {
        bcache_destroy(c);
        return NULL;
    }
    for (size_t i = 0; i < nbufs; i += CHUNK_BUFS) {
        uint8_t *chunk = kalloc(CHUNK_BUFS * BLK_SECTOR);

        if (chunk == NULL) {
            bcache_destroy(c);
            return NULL;
        }
        for (size_t j = 0; j < CHUNK_BUFS; j++)
            c->bufs[i + j].data = chunk + j * BLK_SECTOR;
    }
    for (size_t i = 0; i < nbufs; i++)
        lru_push_front(c, &c->bufs[i]);

    return c;
}

void bcache_destroy(struct bcache *c)
{
    if (c == NULL)
        return;
    if (c->bufs != NULL)
        for (size_t i = 0; i < c->nbufs; i += CHUNK_BUFS)
            kfree(c->bufs[i].data);
    kfree(c->bufs);
    kfree(c->hash);
    kfree(c->bounce);
    kfree(c);
}

static struct buf *lookup(struct bcache *c, uint32_t lba)
{
    for (struct buf *b = c->hash[lba % c->nbufs]; b != NULL; b = b->hash_next)
        if (b->lba == lba && b->valid)
            return b;

    return NULL;
}

/* Least recently used buffer nobody holds, written back first if dirty */
static struct buf *recycle(struct bcache *c)
{
    struct buf *b;

    for (int pass = 0; pass < 2; pass++) {
        for (b = c->lru_tail; b != NULL; b = b->lru_prev)
            if (b->refcount == 0 && !b->dirty)
                break;
        if (b != NULL)
            break;
        /* Every free buffer is dirty: write them all back in one go */
        bcache_sync(c);
    }
    if (b == NULL)
        return NULL;
    if (b->valid)
        hash_remove(c, b);
    b->valid = 0;

    return b;
}

static struct buf *get(struct bcache *c, uint32_t lba, int read)
{
    struct buf *b = lookup(c, lba);

    if (b == NULL) {
        b = recycle(c);
        if (b == NULL) {
            printk("bcache: no free buffer\n");
            return NULL;
        }
        if (read) {
            if (blk_read(c->dev, lba, 1, b->data))
                return NULL;
        } else {
            memset(b->data, 0, BLK_SECTOR);
        }
        b->lba = lba;
        b->valid = 1;
        b->dirty = 0;
        b->hash_next = c->hash[lba % c->nbufs];
        c->hash[lba % c->nbufs] = b;
    }
    b->refcount++;
    lru_unlink(c, b);
    lru_push_front(c, b);

    return b;
}

struct buf *bread(struct bcache *c, uint32_t lba)
{
    return get(c, lba, 1);
}

struct buf *bget_zero(struct bcache *c, uint32_t lba)
{
    return get(c, lba, 0);
}

void bdirty(struct bcache *c, struct buf *b)
{
    if (!b->dirty) {
        b->dirty = 1;
        c->ndirty++;
    }
}

void brelse(struct buf *b)
{
    if (b != NULL && b->refcount > 0)
        b->refcount--;
}

static void sift_down(struct buf **a, size_t start, size_t n)
{
    size_t root = start;

    while (root * 2 + 1 < n) {
        size_t child = root * 2 + 1;

        if (child + 1 < n && a[child]->lba < a[child + 1]->lba)
            child++;
        if (a[root]->lba >= a[child]->lba)
            return;
        struct buf *tmp = a[root];
        a[root] = a[child];
        a[child] = tmp;
        root = child;
    }
}

static void sort_by_lba(struct buf **a, size_t n)
{
    for (size_t i = n / 2; i-- > 0;)
        sift_down(a, i, n);
    for (size_t end = n; end-- > 1;) {
        struct buf *tmp = a[0];
        a[0] = a[end];
        a[end] = tmp;
        sift_down(a, 0, end);
    }
}

int bcache_sync(struct bcache *c)
{
    struct buf **list;
    size_t n = 0;
    int err = 0;

    if (c->ndirty == 0)
        return 0;
    list = kalloc(sizeof(*list) * c->nbufs);
    if (list == NULL) {
        /* Out of memory: one sector at a time */
        for (size_t i = 0; i < c->nbufs; i++) {
            struct buf *b = &c->bufs[i];

            if (b->valid && b->dirty) {
                if (c->write(c->write_ctx, b->lba, 1, b->data))
                    err = -EIO;
                b->dirty = 0;
            }
        }
        c->ndirty = 0;
        return err;
    }
    for (size_t i = 0; i < c->nbufs; i++)
        if (c->bufs[i].valid && c->bufs[i].dirty)
            list[n++] = &c->bufs[i];
    sort_by_lba(list, n);
    for (size_t i = 0; i < n;) {
        size_t run = 1;

        while (i + run < n && run < RUN_MAX && list[i + run]->lba == list[i]->lba + run)
            run++;
        if (run == 1) {
            if (c->write(c->write_ctx, list[i]->lba, 1, list[i]->data))
                err = -EIO;
        } else {
            for (size_t j = 0; j < run; j++)
                memcpy(c->bounce + j * BLK_SECTOR, list[i + j]->data, BLK_SECTOR);
            if (c->write(c->write_ctx, list[i]->lba, (uint32_t) run, c->bounce))
                err = -EIO;
        }
        for (size_t j = 0; j < run; j++)
            list[i + j]->dirty = 0;
        i += run;
    }
    c->ndirty = 0;
    kfree(list);
    if (err)
        printk("bcache: write error on %s\n", c->dev->name);

    return err;
}
