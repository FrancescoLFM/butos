#include <fs/devfs.h>
#include <fs/vfs.h>
#include <fs/blk.h>
#include <drivers/pty.h>
#include <drivers/video/fb.h>
#include <drivers/input/input.h>
#include <drivers/tty.h>
#include <arch/pit.h>
#include <arch/panic.h>
#include <mm/kheap.h>
#include <libs/print.h>
#include <libs/random.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

#define DEVFS_MAX   (20 + INPUT_DEVS_MAX + BLK_MAX)
#define ROOT_INO    1
/* /dev/pts/<n>, there is no struct dev_node for them */
#define PTS_INO     1000
#define VIDEO_GID   44      /* "video" in /etc/group */
#define INPUT_GID   45      /* "input" */

enum dev_kind {
    DEV_NULL, DEV_ZERO, DEV_FULL, DEV_RANDOM, DEV_CONSOLE, DEV_TTY, DEV_TTYS0, DEV_BLOCK, DEV_LINK, DEV_PTMX, DEV_PTS, DEV_FB,
    DEV_DIR, DEV_INPUT, DEV_KEYBOARD, DEV_MOUSE,
};

struct dev_node {
    char name[12];
    enum dev_kind kind;
    mode_t mode;
    uid_t uid;
    gid_t gid;
    uint32_t rdev;
    const char *link;
    struct blk_device *blk;
    struct dev_node *dir;   /* directory it is in, NULL for /dev */
};

static struct dev_node nodes[DEVFS_MAX];
static size_t nnodes;
static uint32_t mount_time;
static const struct vnode_ops devfs_vnode_ops;

static struct dev_node *add_node(const char *name, enum dev_kind kind, mode_t mode, uint32_t rdev,
                                 const char *link, struct blk_device *blk)
{
    struct dev_node *n;

    if (nnodes >= DEVFS_MAX)
        panic("devfs: too many devices");
    n = &nodes[nnodes++];
    strncpy(n->name, name, sizeof(n->name) - 1);
    n->kind = kind;
    n->mode = mode;
    n->rdev = rdev;
    n->link = link;
    n->blk = blk;

    return n;
}

static void input_node(struct dev_node *dir, const char *name, enum dev_kind kind, uint32_t minor)
{
    struct dev_node *n = add_node(name, kind, S_IFCHR | 0660, (13 << 8) | minor, NULL, NULL);

    n->gid = INPUT_GID;
    n->dir = dir;
}

/* Input devices and disks come and go */
static int node_exists(const struct dev_node *n)
{
    if (n->kind == DEV_BLOCK)
        return n->blk->present;

    return n->kind != DEV_INPUT || input_exists((int) (n->rdev & 0xFF) - 64);
}

static void build_nodes(void)
{
    struct dev_node *dir;

    nnodes = 0;
    add_node("null", DEV_NULL, S_IFCHR | 0666, (1 << 8) | 3, NULL, NULL);
    add_node("zero", DEV_ZERO, S_IFCHR | 0666, (1 << 8) | 5, NULL, NULL);
    add_node("full", DEV_FULL, S_IFCHR | 0666, (1 << 8) | 7, NULL, NULL);
    add_node("random", DEV_RANDOM, S_IFCHR | 0666, (1 << 8) | 8, NULL, NULL);
    add_node("urandom", DEV_RANDOM, S_IFCHR | 0666, (1 << 8) | 9, NULL, NULL);
    add_node("tty", DEV_TTY, S_IFCHR | 0666, (5 << 8) | 0, NULL, NULL);
    add_node("console", DEV_CONSOLE, S_IFCHR | 0600, (5 << 8) | 1, NULL, NULL);
    add_node("ttyS0", DEV_TTYS0, S_IFCHR | 0600, (4 << 8) | 64, NULL, NULL);
    add_node("ptmx", DEV_PTMX, S_IFCHR | 0666, (5 << 8) | 2, NULL, NULL);
    add_node("pts", DEV_PTS, S_IFDIR | 0755, 0, NULL, NULL);
    if (fb_device() != NULL)
        add_node("fb0", DEV_FB, S_IFCHR | 0660, (29 << 8) | 0, NULL, NULL)->gid = VIDEO_GID;
    dir = add_node("input", DEV_DIR, S_IFDIR | 0755, 0, NULL, NULL);
    input_node(dir, "keyboard", DEV_KEYBOARD, 32);
    input_node(dir, "mouse", DEV_MOUSE, 33);
    /* All that there may be: see node_exists */
    for (int i = 0; i < INPUT_DEVS_MAX; i++) {
        char name[8];

        ksnprintf(name, sizeof(name), "event%d", i);
        input_node(dir, name, DEV_INPUT, 64 + (uint32_t) i);
    }
    for (int i = 0; i < BLK_MAX; i++) {
        struct blk_device *b = blk_at(i);

        add_node(b->name, DEV_BLOCK, S_IFBLK | 0600, b->rdev, NULL, b);
    }
    add_node("fd", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd", NULL);
    add_node("stdin", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/0", NULL);
    add_node("stdout", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/1", NULL);
    add_node("stderr", DEV_LINK, S_IFLNK | 0777, 0, "/proc/self/fd/2", NULL);
}

/* ---- memory devices ---- */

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
    (void) f; (void) pos;
    random_bytes(buf, n);

    return (ssize_t) n;
}

static ssize_t random_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    (void) f; (void) pos;
    random_mix(buf, n);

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
    int failed = 0;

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
        uint64_t p = (uint64_t) *pos + done;
        uint32_t lba = (uint32_t) (p / BLK_SECTOR), in = (uint32_t) (p % BLK_SECTOR);
        size_t chunk = MIN(n - done, (size_t) (BLK_SECTOR - in)), whole = (n - done) / BLK_SECTOR;

        /* As many as possible with one command. If that fails, one at a time up to the bad one */
        if (!failed && in == 0 && whole > 1 && ((uintptr_t) (buf + done) & 3) == 0) {
            failed = write ? blk_write(b, lba, whole, buf + done) : blk_read(b, lba, whole, buf + done);
            if (!failed)
                done += whole * BLK_SECTOR;
            continue;
        }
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

static int blkdev_fsync(struct file *f)
{
    return blk_flush(f->priv);
}

static void blkdev_close(struct file *f)
{
    ((struct blk_device *) f->priv)->opens--;
}

static const struct file_ops blk_ops = {
    .read = blkdev_read, .write = blkdev_write, .ioctl = blkdev_ioctl, .poll = dev_poll,
    .fsync = blkdev_fsync, .close = blkdev_close,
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
        vp->uid = nodes[idx].uid;
        vp->gid = nodes[idx].gid;
    }
    *out = vp;

    return 0;
}

static int is_pts_dir(struct vnode *vp)
{
    struct dev_node *n = vp->priv;

    return n != NULL && n->kind == DEV_PTS;
}

static int pts_lookup(struct vnode *dir, const char *name, struct vnode **out)
{
    char again[8];
    struct vnode *vp;
    int n = 0;

    if (!strcmp(name, "..")) {
        *out = vnode_get(dir->mnt->root);
        return 0;
    }
    for (const char *p = name; *p >= '0' && *p <= '9' && n < PTY_MAX; p++)
        n = n * 10 + (*p - '0');
    ksnprintf(again, sizeof(again), "%d", n);
    if (strcmp(again, name) || !pty_exists(n))
        return -ENOENT;
    vp = vnode_find(dir->mnt, PTS_INO + (uint32_t) n);
    if (vp == NULL) {
        const struct vattr *va = pty_attr(n);

        vp = vnode_new(dir->mnt, PTS_INO + (uint32_t) n, S_IFCHR | va->mode, &devfs_vnode_ops, NULL);
        if (vp == NULL)
            return -ENOMEM;
        vp->uid = va->uid;
        vp->gid = va->gid;
        vp->rdev = (PTY_MAJOR << 8) | (uint32_t) n;
    }
    *out = vp;

    return 0;
}

static int devfs_lookup(struct vnode *dir, const char *name, struct vnode **out)
{
    if (is_pts_dir(dir))
        return pts_lookup(dir, name, out);
    if (dir->priv != NULL && !strcmp(name, "..")) {
        *out = vnode_get(dir->mnt->root);
        return 0;
    }
    for (size_t i = 0; i < nnodes; i++)
        if (nodes[i].dir == dir->priv && !strcmp(nodes[i].name, name) && node_exists(&nodes[i]))
            return node_vnode(dir->mnt, i, out);

    return -ENOENT;
}

static int devfs_readdir(struct vnode *dir, off_t *pos, filldir_t fill, void *ctx)
{
    if (is_pts_dir(dir)) {
        for (int i = (int) (*pos - 2); i < PTY_MAX; i++) {
            char name[8];

            ksnprintf(name, sizeof(name), "%d", i);
            if (pty_exists(i) && fill(ctx, name, PTS_INO + (uint32_t) i, DT_CHR, (off_t) i + 3))
                break;
            *pos = (off_t) i + 3;
        }
        return 0;
    }
    for (size_t i = (size_t) (*pos - 2); i < nnodes; i++) {
        if (nodes[i].dir == dir->priv && node_exists(&nodes[i]) &&
            fill(ctx, nodes[i].name, (uint32_t) i + 2, mode_to_dtype(nodes[i].mode), (off_t) i + 3))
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

    st->st_nlink = S_ISDIR(vp->mode) ? 2 : 1;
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
    struct dev_node *n = vp->priv;

    if (va->mask & VA_MODE)
        vp->mode = (vp->mode & S_IFMT) | va->mode;
    if (va->mask & VA_OWNER) {
        vp->uid = va->uid;
        vp->gid = va->gid;
    }
    /* The vnode won't last */
    if (n != NULL) {
        n->mode = vp->mode;
        n->uid = vp->uid;
        n->gid = vp->gid;
    } else if (vp->ino >= PTS_INO && pty_exists((int) (vp->ino - PTS_INO))) {
        struct vattr *pa = pty_attr((int) (vp->ino - PTS_INO));

        pa->mode = vp->mode & 07777;
        pa->uid = vp->uid;
        pa->gid = vp->gid;
    }

    return 0;
}

static int devfs_open(struct vnode *vp, struct file *f)
{
    struct dev_node *n = vp->priv;

    if (vp->ino >= PTS_INO)
        return pty_open_slave((int) (vp->ino - PTS_INO), f);
    if (S_ISDIR(vp->mode))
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
    case DEV_PTMX:
        return pty_open_master(f);
    case DEV_FB:
        return fb_open(f);
    case DEV_INPUT:
        return input_open((int) (n->rdev & 0xFF) - 64, f);
    case DEV_KEYBOARD:
        return input_open_dev(&input_keyboard, f);
    case DEV_MOUSE:
        return input_open_dev(&input_mouse, f);
    case DEV_BLOCK:
        if (!n->blk->present)
            return -ENXIO;
        f->ops = &blk_ops;
        f->priv = n->blk;
        n->blk->opens++;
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
    if (nnodes == 0)
        build_nodes();
    mount_time = time_now();
    m->root = vnode_new(m, ROOT_INO, S_IFDIR | 0755, &devfs_vnode_ops, NULL);

    return m->root == NULL ? -ENOMEM : 0;
}

const struct fs_type devfs_fs_type = {
    .name = "devfs",
    .mount = devfs_mount,
};
