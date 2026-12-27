/* ext2: inodes and the data of files */

#include <fs/ext2/ext2.h>
#include <arch/pit.h>
#include <libs/string.h>
#include <butos/errno.h>

/* Blocks read together when the file is read in order */
#define READ_AHEAD      16

/* ---- inode table ---- */

static struct buf *inode_buf(struct ext2_fs *fs, uint32_t ino, uint32_t *off)
{
    uint32_t per = fs->sb.s_inodes_per_group, i = (ino - 1) % per;
    uint32_t at = i * fs->inode_size;

    if (ino == 0 || ino > fs->sb.s_inodes_count) {
        ext2_corrupt(fs, "there is no such inode", ino);
        return NULL;
    }
    *off = at % fs->bsize;

    return bread(fs->bc, fs->groups[(ino - 1) / per].bg_inode_table + at / fs->bsize);
}

int ext2_node_load(struct ext2_fs *fs, uint32_t ino, struct ext2_node *n)
{
    uint32_t off;
    struct buf *b = inode_buf(fs, ino, &off);

    if (b == NULL)
        return -EIO;
    memset(n, 0, sizeof(*n));
    n->ino = ino;
    memcpy(&n->raw, b->data + off, sizeof(n->raw));
    brelse(b);

    return 0;
}

int ext2_node_flush(struct ext2_fs *fs, struct ext2_node *n)
{
    uint32_t off;
    struct buf *b = inode_buf(fs, n->ino, &off);

    if (b == NULL)
        return -EIO;
    memcpy(b->data + off, &n->raw, sizeof(n->raw));
    bdirty(fs->bc, b);
    brelse(b);

    return 0;
}

/* ---- block map ---- */

/* How to get to a block of the file: the pointer in the inode, then one in each block of
   pointers. Returns how many of the latter there are, -1 if files can't be that large */
static int map_path(struct ext2_fs *fs, uint32_t index, uint32_t path[4])
{
    uint32_t p = fs->ptrs;

    if (index < EXT2_NDIR) {
        path[0] = index;
        return 0;
    }
    index -= EXT2_NDIR;
    if (index < p) {
        path[0] = EXT2_NDIR;
        path[1] = index;
        return 1;
    }
    index -= p;
    if (index < p * p) {
        path[0] = EXT2_NDIR + 1;
        path[1] = index / p;
        path[2] = index % p;
        return 2;
    }
    index -= p * p;
    if (index / p / p < p) {
        path[0] = EXT2_NDIR + 2;
        path[1] = index / p / p;
        path[2] = index / p % p;
        path[3] = index % p;
        return 3;
    }

    return -1;
}

static int block_ok(struct ext2_fs *fs, uint32_t block)
{
    return block > fs->sb.s_first_data_block && block < fs->sb.s_blocks_count;
}

/* A block for the file, in the group of its inode or after its last one */
static int node_block(struct ext2_fs *fs, struct ext2_node *n, uint32_t *block)
{
    uint32_t goal = n->last_block ? n->last_block + 1
                  : fs->sb.s_first_data_block + (n->ino - 1) / fs->sb.s_inodes_per_group * fs->sb.s_blocks_per_group;
    int err = ext2_block_alloc(fs, goal, block);

    if (!err) {
        n->last_block = *block;
        n->raw.i_blocks += fs->bsize / BLK_SECTOR;
    }

    return err;
}

int ext2_map(struct ext2_fs *fs, struct ext2_node *n, uint32_t index, int create, uint32_t *block, int *fresh)
{
    uint32_t path[4], *ptr;
    int depth = map_path(fs, index, path);
    struct buf *b = NULL, *next;
    int err = 0;

    *block = 0;
    if (depth < 0)
        return create ? -EFBIG : 0;
    ptr = &n->raw.i_block[path[0]];
    for (int level = 0; ; level++) {
        int new = 0;

        if (*ptr == 0) {
            if (!create)
                break;
            err = node_block(fs, n, ptr);
            if (err) {
                *ptr = 0;
                break;
            }
            new = 1;
            if (b != NULL)
                bdirty(fs->bc, b);
        } else if (!block_ok(fs, *ptr)) {
            err = ext2_corrupt(fs, "wrong block in inode", n->ino);
            break;
        }
        if (level == depth) {
            *block = *ptr;
            if (new)
                *fresh = 1;
            break;
        }
        next = new ? bget_zero(fs->bc, *ptr) : bread(fs->bc, *ptr);
        if (next == NULL) {
            err = -EIO;
            break;
        }
        if (new) {
            /* It may be in the cache from an earlier life */
            memset(next->data, 0, fs->bsize);
            bdirty(fs->bc, next);
        }
        brelse(b);
        b = next;
        ptr = (uint32_t *) (void *) b->data + path[level + 1];
    }
    brelse(b);

    return err;
}

/* Frees what is below a pointer, but for the first keep blocks of the file */
static int free_tree(struct ext2_fs *fs, struct ext2_node *n, uint32_t *ptr, int depth, uint32_t keep)
{
    uint32_t span = 1, first;
    struct buf *b;
    int err = 0;

    if (*ptr == 0)
        return 0;
    if (!block_ok(fs, *ptr))
        return ext2_corrupt(fs, "wrong block in inode", n->ino);
    if (depth > 0) {
        for (int i = 1; i < depth; i++)
            span *= fs->ptrs;
        b = bread(fs->bc, *ptr);
        if (b == NULL)
            return -EIO;
        first = keep / span;
        for (uint32_t i = first; i < fs->ptrs && !err; i++)
            err = free_tree(fs, n, (uint32_t *) (void *) b->data + i, depth - 1, i == first ? keep % span : 0);
        bdirty(fs->bc, b);
        brelse(b);
        if (err)
            return err;
    }
    if (keep == 0) {
        ext2_block_free(fs, *ptr);
        n->raw.i_blocks -= fs->bsize / BLK_SECTOR;
        *ptr = 0;
    }

    return 0;
}

int ext2_shrink(struct ext2_fs *fs, struct ext2_node *n, uint32_t blocks)
{
    uint32_t span = 1, first = EXT2_NDIR;
    int err = 0;

    for (uint32_t i = blocks; i < EXT2_NDIR && !err; i++)
        err = free_tree(fs, n, &n->raw.i_block[i], 0, 0);
    for (int depth = 1; depth <= 3 && !err; depth++) {
        span *= fs->ptrs;
        /* The blocks to keep may be before this tree, in it or after it */
        if (blocks < first + span)
            err = free_tree(fs, n, &n->raw.i_block[EXT2_NDIR + depth - 1], depth, blocks > first ? blocks - first : 0);
        first += span;
    }
    n->last_block = 0;

    return err;
}

/* ---- data ---- */

/* Reads this block and those after it with one request, when they follow each other on the disk */
static void read_ahead(struct ext2_fs *fs, struct ext2_node *n, uint32_t index, uint32_t block)
{
    uint32_t end = (n->raw.i_size + fs->bsize - 1) / fs->bsize, count = 1, next;

    while (count < READ_AHEAD && index + count < end && !ext2_map(fs, n, index + count, 0, &next, NULL) &&
           next == block + count)
        count++;
    if (count > 1)
        bprefetch(fs->bc, block, count);
}

ssize_t ext2_file_read(struct ext2_fs *fs, struct ext2_node *n, void *buf, size_t count, uint32_t pos)
{
    uint8_t *out = buf;
    size_t done = 0;

    if (pos >= n->raw.i_size)
        return 0;
    count = MIN(count, n->raw.i_size - pos);
    while (done < count) {
        uint32_t at = pos + (uint32_t) done, in = at % fs->bsize, block;
        size_t chunk = MIN(count - done, (size_t) (fs->bsize - in));
        struct buf *b;
        int err = ext2_map(fs, n, at / fs->bsize, 0, &block, NULL);

        if (err)
            return done ? (ssize_t) done : err;
        if (block == 0) {
            memset(out + done, 0, chunk);
        } else {
            if (!bcached(fs->bc, block))
                read_ahead(fs, n, at / fs->bsize, block);
            b = bread(fs->bc, block);
            if (b == NULL)
                return done ? (ssize_t) done : -EIO;
            memcpy(out + done, b->data + in, chunk);
            brelse(b);
        }
        done += chunk;
    }

    return (ssize_t) done;
}

ssize_t ext2_file_write(struct ext2_fs *fs, struct ext2_node *n, const void *buf, size_t count, uint32_t pos)
{
    const uint8_t *in = buf;
    size_t done = 0;
    int err = 0;

    while (done < count) {
        uint32_t at = pos + (uint32_t) done, off = at % fs->bsize, block;
        size_t chunk = MIN(count - done, (size_t) (fs->bsize - off));
        int fresh = 0;
        struct buf *b;

        err = ext2_map(fs, n, at / fs->bsize, 1, &block, &fresh);
        if (err)
            break;
        b = fresh || chunk == fs->bsize ? bget_zero(fs->bc, block) : bread(fs->bc, block);
        if (b == NULL) {
            err = -EIO;
            break;
        }
        if (fresh && chunk < fs->bsize)
            memset(b->data, 0, fs->bsize);
        memcpy(b->data + off, in + done, chunk);
        bdirty(fs->bc, b);
        brelse(b);
        done += chunk;
        if (at + chunk > n->raw.i_size)
            n->raw.i_size = at + (uint32_t) chunk;
    }
    if (err) {
        /* Blocks of pointers without anything to point to */
        ext2_shrink(fs, n, (n->raw.i_size + fs->bsize - 1) / fs->bsize);
        if (done == 0) {
            ext2_node_flush(fs, n);
            return err;
        }
    }
    n->raw.i_mtime = n->raw.i_ctime = time_now();
    ext2_node_flush(fs, n);

    return (ssize_t) done;
}

int ext2_file_truncate(struct ext2_fs *fs, struct ext2_node *n, uint32_t size)
{
    uint32_t old = n->raw.i_size, block;
    int err = 0;

    if (size < old) {
        err = ext2_shrink(fs, n, (size + fs->bsize - 1) / fs->bsize);
        /* What was after the end must not come back if the file grows */
        if (!err && size % fs->bsize) {
            err = ext2_map(fs, n, size / fs->bsize, 0, &block, NULL);
            if (!err && block) {
                struct buf *b = bread(fs->bc, block);

                if (b == NULL)
                    return -EIO;
                memset(b->data + size % fs->bsize, 0, fs->bsize - size % fs->bsize);
                bdirty(fs->bc, b);
                brelse(b);
            }
        }
    } else if (size > old) {
        uint32_t path[4];

        if (map_path(fs, (size - 1) / fs->bsize, path) < 0)
            return -EFBIG;
    }
    n->raw.i_size = size;
    n->raw.i_mtime = n->raw.i_ctime = time_now();
    ext2_node_flush(fs, n);

    return err;
}
