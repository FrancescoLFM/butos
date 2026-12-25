#include <fs/devfs.h>
#include <fs/vfs.h>
#include <drivers/console.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/poll.h>

#define DEV_MAJOR(rdev)     ((rdev) >> 8)

enum dev_kind { DEV_CONSOLE, DEV_NULL, DEV_ZERO };

struct dev_node {
    const char *name;
    enum dev_kind kind;
    __b_dev_t rdev;     /* major << 8 | minor, as on Linux */
};

static const struct dev_node dev_nodes[] = {
    { "console",    DEV_CONSOLE,    (5 << 8) | 1 },
    { "tty",        DEV_CONSOLE,    (5 << 8) | 0 },
    { "null",       DEV_NULL,       (1 << 8) | 3 },
    { "zero",       DEV_ZERO,       (1 << 8) | 5 },
};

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

static int dev_poll(struct file *f, int events)
{
    (void) f;
    return events & (POLLIN | POLLOUT);
}

static const struct dev_node *dev_lookup(const char *path)
{
    const char *name = path + strlen(DEVFS_ROOT);

    if (*name != '/')
        return NULL;
    name++;
    for (size_t i = 0; i < ARR_SIZE(dev_nodes); i++)
        if (strcmp(dev_nodes[i].name, name) == 0)
            return &dev_nodes[i];

    return NULL;
}

static void dev_fill_stat(const struct dev_node *node, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = 2;
    st->st_blksize = 1024;
    st->st_nlink = 1;
    if (node == NULL) {
        st->st_ino = 1;
        st->st_mode = S_IFDIR | 0755;
        st->st_nlink = 2;
        return;
    }
    st->st_ino = (__b_ino_t) (node - dev_nodes) + 2;
    st->st_mode = S_IFCHR | 0666;
    st->st_rdev = node->rdev;
}

static int dev_stat(struct file *f, struct stat *st)
{
    return devfs_stat(f->path, st);
}

static const struct file_ops null_ops = {
    .read = null_read,
    .write = null_write,
    .poll = dev_poll,
    .stat = dev_stat,
};

static const struct file_ops zero_ops = {
    .read = zero_read,
    .write = null_write,
    .poll = dev_poll,
    .stat = dev_stat,
};

static int devdir_getdents(struct file *f, void *buf, size_t n)
{
    size_t used = 0;
    uint32_t index = (uint32_t) f->offset;
    size_t count = ARR_SIZE(dev_nodes) + 2;

    while (index < count) {
        const char *name = index == 0 ? "." : index == 1 ? ".." : dev_nodes[index - 2].name;
        unsigned char type = index < 2 ? DT_DIR : DT_CHR;

        if (dirent_emit(buf, n, &used, index + 1, index + 1, type, name))
            break;
        index++;
    }
    f->offset = (off_t) index;
    if (used == 0 && index < count)
        return -EINVAL;

    return (int) used;
}

static const struct file_ops devdir_ops = {
    .getdents = devdir_getdents,
    .stat = dev_stat,
};

int devfs_open(const char *path, int flags, struct file **out)
{
    const struct dev_node *node;
    struct file *f;
    struct stat st;

    if (strcmp(path, DEVFS_ROOT) == 0) {
        if ((flags & O_ACCMODE) != O_RDONLY)
            return -EISDIR;
        f = file_alloc(&devdir_ops, flags, S_IFDIR | 0755, NULL, path);
        if (f == NULL)
            return -ENOMEM;
        *out = f;
        return 0;
    }
    node = dev_lookup(path);
    if (node == NULL)
        return (flags & O_CREAT) ? -EACCES : -ENOENT;
    if ((flags & O_CREAT) && (flags & O_EXCL))
        return -EEXIST;
    if (flags & O_DIRECTORY)
        return -ENOTDIR;

    switch (node->kind) {
    case DEV_CONSOLE:
        return console_open(flags, path, out);
    case DEV_NULL:
        f = file_alloc(&null_ops, flags, 0, NULL, path);
        break;
    case DEV_ZERO:
    default:
        f = file_alloc(&zero_ops, flags, 0, NULL, path);
        break;
    }
    if (f == NULL)
        return -ENOMEM;
    dev_fill_stat(node, &st);
    f->mode = st.st_mode;
    *out = f;

    return 0;
}

int devfs_stat(const char *path, struct stat *st)
{
    const struct dev_node *node = NULL;

    if (strcmp(path, DEVFS_ROOT) != 0) {
        node = dev_lookup(path);
        if (node == NULL)
            return -ENOENT;
    }
    dev_fill_stat(node, st);

    return 0;
}
