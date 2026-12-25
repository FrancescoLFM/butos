#include <fs/devfs.h>
#include <fs/vfs.h>
#include <fs/blk.h>
#include <drivers/tty.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

#define DEVFS_MAX   (16 + BLK_MAX)
#define ROOT_INO    1

enum dev_kind {
    DEV_NULL, DEV_ZERO, DEV_FULL, DEV_RANDOM, DEV_CONSOLE, DEV_TTY, DEV_TTYS0, DEV_BLOCK, DEV_LINK,
};

struct dev_node {
    char name[8];
    enum dev_kind kind;
    mode_t mode;
    uint32_t rdev;
    const char *link;
    struct blk_device *blk;
};

static struct dev_node nodes[DEVFS_MAX];
static size_t nnodes;
static uint32_t mount_time;
static const struct vnode_ops devfs_vnode_ops;

static void add_node(const char *name, enum dev_kind kind, mode_t mode, uint32_t rdev, const char *link,
                     struct blk_device *blk)
{
    struct dev_node *n;

    if (nnodes >= DEVFS_MAX)
        return;
    n = &nodes[nnodes++];
    strncpy(n->name, name, sizeof(n->name) - 1);
    n->kind = kind;
    n->mode = mode;
    n->rdev = rdev;
    n->link = link;
    n->blk = blk;
}

static void build_nodes(void)
{
    nnodes = 0;
    add_node("null", DEV_NULL, S_IFCHR | 0666, (1 << 8) | 3, NULL, NULL);
    add_node("zero", DEV_ZERO, S_IFCHR | 0666, (1 << 8) | 5, NULL, NULL);
    add_node("full", DEV_FULL, S_IFCHR | 0666, (1 << 8) | 7, NULL, NULL);
    add_node("random", DEV_RANDOM, S_IFCHR | 0666, (1 << 8) | 8, NULL, NULL);
    add_node("urandom", DEV_RANDOM, S_IFCHR | 0666, (1 << 8) | 9, NULL, NULL);
    add_node("tty", DEV_TTY, S_IFCHR | 0666, (5 << 8) | 0, NULL, NULL);
    add_node("console", DEV_CONSOLE, S_IFCHR | 0600, (5 << 8) | 1, NULL, NULL);
    add_node("ttyS0", DEV_TTYS0, S_IFCHR | 0660, (4 << 8) | 64, NULL, NULL);
    for (int i = 0; i < blk_count(); i++) {
        struct blk_device *b = blk_at(i);

        add_node(b->name, DEV_BLOCK, S_IFBLK | 0660, b->rdev, NULL, b);
    }
    add_node("fd", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd", NULL);
    add_node("stdin", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/0", NULL);
    add_node("stdout", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/1", NULL);
    add_node("stderr", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/2", NULL);
}

/* ---- memory devices ---- */

static uint64_t rand_state;

static uint64_t rdtsc(void)
{
    uint32_t lo, hi;

    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t) hi << 32) | lo;
}

/* xorshift64*, reseeded with the time stamp counter on every read */
static uint32_t rand_next(void)
{
    rand_state ^= rand_state >> 12;
    rand_state ^= rand_state << 25;
    rand_state ^= rand_state >> 27;

    return (uint32_t) ((rand_state * 0x2545F4914F6CDD1DULL) >> 32);
}

static void rand_mix(uint64_t v)
{
    rand_state ^= v + 0x9E3779B97F4A7C15ULL + (rand_state << 6) + (rand_state >> 2);
    if (rand_state == 0)
        rand_state = 0x853C49E6748FEA9BULL;
}

static ssize_t null_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    (void) f; (void) buf; (void) n; (void) pos;
    return 0;
}

static ssize_t null_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    (void) f; (void) buf; (void) pos;
    return (ssize_t) n;
}

static ssize_t zero_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    (void) f; (void) pos;
    memset(buf, 0, n);
    return (ssize_t) n;
}

static ssize_t full_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    (void) f; (void) buf; (void) n; (void) pos;
    return -ENOSPC;
}

static ssize_t random_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    uint8_t *out = buf;

    (void) f; (void) pos;
    rand_mix(rdtsc() ^ ((uint64_t) ticks << 32));
    for (size_t i = 0; i < n; i += 4) {
        uint32_t r = rand_next();

        memcpy(out + i, &r, MIN((size_t) 4, n - i));
    }

    return (ssize_t) n;
}

static ssize_t random_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    const uint8_t *in = buf;

    (void) f; (void) pos;
    for (size_t i = 0; i < n; i++)
        rand_mix(in[i] | ((uint64_t) i << 8));

    return (ssize_t) n;
}

static int dev_poll(struct file *f, int events)
{
    (void) f;
    return events & (POLLIN | POLLOUT);
}

static const struct file_ops null_ops = {
    .read = null_read, .write = null_write, .poll = dev_poll, .stat = vnode_file_stat,
};
static const struct file_ops zero_ops = {
    .read = zero_read, .write = null_write, .poll = dev_poll, .stat = vnode_file_stat,
};
static const struct file_ops full_ops = {
    .read = zero_read, .write = full_write, .poll = dev_poll, .stat = vnode_file_stat,
};
static const struct file_ops random_ops = {
    .read = random_read, .write = random_write, .poll = dev_poll, .stat = vnode_file_stat,
};

/* ---- block devices ---- */

static ssize_t blk_transfer(struct file *f, uint8_t *buf, size_t n, off_t *pos, int write)
{
    struct blk_device *b = f->priv;
    uint64_t size = (uint64_t) b->sectors * BLK_SECTOR;
    uint8_t *sector;
    size_t done = 0;

    if (*pos < 0)
        return -EINVAL;
    if ((uint64_t) *pos >= size)
        return write ? -ENOSPC : 0;
    if ((uint64_t) *pos + n > size)
        n = (size_t) (size - (uint64_t) *pos);
    sector = kalloc(BLK_SECTOR);
    if (sector == NULL)
        return -ENOMEM;
    while (done < n) {
        uint32_t p = (uint32_t) *pos + (uint32_t) done;
        uint32_t lba = p / BLK_SECTOR, in = p % BLK_SECTOR;
        size_t chunk = MIN(n - done, (size_t) (BLK_SECTOR - in));

        if (in != 0 || chunk != BLK_SECTOR || !write) {
            if (blk_read(b, lba, 1, sector))
                break;
        }
        if (write) {
            memcpy(sector + in, buf + done, chunk);
            if (blk_write(b, lba, 1, sector))
                break;
        } else {
            memcpy(buf + done, sector + in, chunk);
        }
        done += chunk;
    }
    kfree(sector);
    if (done == 0 && n > 0)
        return -EIO;
    *pos += (off_t) done;

    return (ssize_t) done;
}

static ssize_t blkdev_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    return blk_transfer(f, buf, n, pos, 0);
}

static ssize_t blkdev_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    return blk_transfer(f, (uint8_t *) buf, n, pos, 1);
}

static int blkdev_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    (void) f; (void) request; (void) arg;
    return -ENOTTY;
}

static const struct file_ops blk_ops = {
    .read = blkdev_read, .write = blkdev_write, .ioctl = blkdev_ioctl, .poll = dev_poll,
    .stat = vnode_file_stat,
};

/* ---- vnode ops ---- */

static int node_vnode(struct mount *m, size_t idx, struct vnode **out)
{
    uint32_t ino = (uint32_t) idx + 2;
    struct vnode *vp = vnode_find(m, ino);

    if (vp == NULL) {
        vp = vnode_new(m, ino, nodes[idx].mode, &devfs_vnode_ops, &nodes[idx]);
        if (vp == NULL)
            return -ENOMEM;
        vp->rdev = nodes[idx].rdev;
    }
    *out = vp;

    return 0;
}

static int devfs_lookup(struct vnode *dir, const char *name, struct vnode **out)
{
    for (size_t i = 0; i < nnodes; i++)
        if (!strcmp(nodes[i].name, name))
            return node_vnode(dir->mnt, i, out);

    return -ENOENT;
}

static int devfs_readdir(struct vnode *dir, off_t *pos, filldir_t fill, void *ctx)
{
    (void) dir;
    for (size_t i = (size_t) (*pos - 2); i < nnodes; i++) {
        if (fill(ctx, nodes[i].name, (uint32_t) i + 2, mode_to_dtype(nodes[i].mode), (off_t) i + 3))
            break;
        *pos = (off_t) i + 3;
    }

    return 0;
}

static int devfs_readlink(struct vnode *vp, char *buf, size_t size)
{
    struct dev_node *n = vp->priv;
    size_t len = MIN(size, strlen(n->link));

    memcpy(buf, n->link, len);

    return (int) len;
}

static int devfs_getattr(struct vnode *vp, struct stat *st)
{
    struct dev_node *n = vp->priv;

    st->st_nlink = vp->ino == ROOT_INO ? 2 : 1;
    st->st_blksize = 1024;
    st->st_atime = st->st_mtime = st->st_ctime = (__b_time_t) mount_time;
    if (n != NULL && n->kind == DEV_BLOCK) {
        st->st_size = (off_t) MIN((uint64_t) n->blk->sectors * BLK_SECTOR, (uint64_t) 0x7FFFFFFF);
        st->st_blksize = BLK_SECTOR;
    } else if (n != NULL && n->kind == DEV_LINK) {
        st->st_size = (off_t) strlen(n->link);
    }

    return 0;
}

static int devfs_setattr(struct vnode *vp, const struct vattr *va)
{
    (void) vp; (void) va;
    return 0;
}

static int devfs_open(struct vnode *vp, struct file *f)
{
    struct dev_node *n = vp->priv;

    if (n == NULL)
        return 0;
    switch (n->kind) {
    case DEV_NULL:
        f->ops = &null_ops;
        return 0;
    case DEV_ZERO:
        f->ops = &zero_ops;
        return 0;
    case DEV_FULL:
        f->ops = &full_ops;
        return 0;
    case DEV_RANDOM:
        f->ops = &random_ops;
        return 0;
    case DEV_CONSOLE:
        return tty_open(&tty_console, f);
    case DEV_TTYS0:
        return tty_open(&tty_serial, f);
    case DEV_TTY:
        return tty_open_ctty(f);
    case DEV_BLOCK:
        f->ops = &blk_ops;
        f->priv = n->blk;
        return 0;
    default:
        return -ENXIO;
    }
}

static const struct vnode_ops devfs_vnode_ops = {
    .lookup = devfs_lookup,
    .readdir = devfs_readdir,
    .readlink = devfs_readlink,
    .getattr = devfs_getattr,
    .setattr = devfs_setattr,
    .open = devfs_open,
};

static int devfs_mount(struct mount *m, const char *source, const void *data)
{
    (void) source;
    (void) data;
    if (nnodes == 0) {
        build_nodes();
        rand_mix(rdtsc() ^ time_now());
    }
    mount_time = time_now();
    m->root = vnode_new(m, ROOT_INO, S_IFDIR | 0755, &devfs_vnode_ops, NULL);

    return m->root == NULL ? -ENOMEM : 0;
}

const struct fs_type devfs_fs_type = {
    .name = "devfs",
    .mount = devfs_mount,
};
