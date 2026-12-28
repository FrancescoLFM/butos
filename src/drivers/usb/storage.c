/*
 * USB disks: sticks, card readers, external disks. "Bulk-Only Transport": a
 * SCSI command wrapped in a packet, the data, a packet with the result, always
 * in this order. An error leaves the two sides at different points of it, and
 * they have to agree again (recover).
 */

#include <drivers/usb/usb.h>
#include <drivers/usb/storage.h>
#include <fs/blk.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>

#define SUBCLASS_SCSI       0x06
#define PROTOCOL_BULK_ONLY  0x50

#define BULK_ONLY_RESET     0xFF
#define GET_MAX_LUN         0xFE

#define CBW_SIGNATURE       0x43425355u
#define CSW_SIGNATURE       0x53425355u

struct cbw {
    uint32_t signature, tag, length;
    uint8_t flags;              /* USB_IN: from the disk */
    uint8_t lun;
    uint8_t command_len;
    uint8_t command[16];
} __packed;

struct csw {
    uint32_t signature, tag, residue;
    uint8_t status;             /* 0: done, 1: the command has failed, 2: out of step */
} __packed;

#define TEST_UNIT_READY     0x00
#define REQUEST_SENSE       0x03
#define INQUIRY             0x12
#define READ_CAPACITY       0x25
#define READ_10             0x28
#define WRITE_10            0x2A
#define SYNCHRONIZE_CACHE   0x35

#define SENSE_NOT_READY     0x02
#define SENSE_ILLEGAL       0x05
#define ASC_NO_MEDIUM       0x3A

#define TRIES               3
#define COMMAND_MS          5000
#define DATA_MS             20000       /* a disk may have to start spinning */
#define READY_TRIES         100         /* one every 100 ms */

#define LUNS_MAX            BLK_USB_DISKS

struct storage {
    struct usb_dev *dev;
    uint8_t iface;
    int gone;
    int refs;                   /* the interface, and each disk */
    struct usb_bulk in, out;
    uint32_t tag;
    int bad_residue;            /* it says that data is missing when it isn't */
    /* In memory of the heap, where the controller can reach them */
    struct cbw cbw;
    struct csw csw;
    uint8_t reply[36];
    struct usb_disk *luns[LUNS_MAX];
};

struct usb_disk {
    struct storage *storage;
    uint8_t lun;
    int no_flush;
};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

static void put(struct storage *s)
{
    if (--s->refs == 0)
        kfree(s);
}

static int recover(struct storage *s)
{
    int r = usb_control_polled(s->dev, USB_CLASS | USB_INTERFACE, BULK_ONLY_RESET, 0, s->iface), e;

    if (r < 0)
        return r;
    usb_pause(1, 1);
    r = usb_bulk_clear(&s->in);
    e = usb_bulk_clear(&s->out);

    return r ? r : e;
}

/*
 * One command. 0, 1 if the disk says that it failed (the reason is for
 * REQUEST SENSE), or -errno. *done is how much data has come or gone.
 */
static int transport(struct storage *s, uint8_t lun, const uint8_t *cmd, size_t cmd_len, void *buf, size_t len, int in,
                     size_t *done)
{
    int r;

    *done = 0;
    if (s->gone)
        return -ENODEV;
    memset(&s->cbw, 0, sizeof(s->cbw));
    s->cbw.signature = CBW_SIGNATURE;
    s->cbw.tag = ++s->tag;
    s->cbw.length = len;
    s->cbw.flags = in ? USB_IN : 0;
    s->cbw.lun = lun;
    s->cbw.command_len = (uint8_t) cmd_len;
    memcpy(s->cbw.command, cmd, cmd_len);
    r = usb_bulk(&s->out, &s->cbw, sizeof(s->cbw), COMMAND_MS);
    if (r != (int) sizeof(s->cbw))
        goto broken;

    if (len > 0) {
        struct usb_bulk *b = in ? &s->in : &s->out;

        r = usb_bulk(b, buf, len, DATA_MS);
        /* It may refuse the data, or the rest of it: the result comes anyway */
        if (r == -EPIPE)
            r = usb_bulk_clear(b);
        if (r < 0)
            goto broken;
        *done = (size_t) r;
    }

    memset(&s->csw, 0, sizeof(s->csw));
    r = usb_bulk(&s->in, &s->csw, sizeof(s->csw), DATA_MS);
    if (r == -EPIPE) {
        r = usb_bulk_clear(&s->in);
        if (!r)
            r = usb_bulk(&s->in, &s->csw, sizeof(s->csw), DATA_MS);
    }
    if (r != (int) sizeof(s->csw) || s->csw.signature != CSW_SIGNATURE || s->csw.tag != s->tag || s->csw.status > 1)
        goto broken;
    if (!s->bad_residue && s->csw.residue <= len)
        *done = MIN(*done, len - s->csw.residue);

    return s->csw.status;

broken:
    recover(s);

    return r < 0 ? r : -EIO;
}

/* After a command that failed: SENSE_*, with the details in *asc, or -errno. The disk forgets it */
static int sense(struct storage *s, uint8_t lun, uint8_t *asc)
{
    const uint8_t cmd[6] = { REQUEST_SENSE, 0, 0, 0, 18, 0 };
    size_t done;
    int r;

    memset(s->reply, 0, sizeof(s->reply));
    r = transport(s, lun, cmd, sizeof(cmd), s->reply, 18, 1, &done);
    if (r)
        return r < 0 ? r : -EIO;
    *asc = s->reply[12];

    return s->reply[2] & 0x0F;
}

/* A command that needs all of its data, more than once if it fails */
static int command(struct storage *s, uint8_t lun, const uint8_t *cmd, size_t cmd_len, void *buf, size_t len, int in,
                   int *key)
{
    int r = -EIO;

    *key = 0;
    for (int i = 0; i < TRIES && !s->gone; i++) {
        size_t done;
        uint8_t asc;

        r = transport(s, lun, cmd, cmd_len, buf, len, in, &done);
        if (r == 0 && done == len)
            return 0;
        if (r == 1) {
            *key = sense(s, lun, &asc);
            if (*key == SENSE_ILLEGAL)
                return -EIO;
        }
        if (r >= 0)
            r = -EIO;
    }

    return r;
}

int usb_disk_access(struct usb_disk *d, uint32_t n, uint32_t lba, void *buf, int write)
{
    const uint8_t cmd[10] = {
        write ? WRITE_10 : READ_10, 0, (uint8_t) (lba >> 24), (uint8_t) (lba >> 16), (uint8_t) (lba >> 8),
        (uint8_t) lba, 0, (uint8_t) (n >> 8), (uint8_t) n, 0
    };
    int key, r;

    if (n == 0 || n * BLK_SECTOR > USB_BULK_MAX)
        return -EINVAL;
    r = command(d->storage, d->lun, cmd, sizeof(cmd), buf, n * BLK_SECTOR, !write, &key);
    if (r && !d->storage->gone)
        printk("usb: %s: can't %s sector %u (error %d, sense %d)\n", d->storage->dev->name, write ? "write" : "read",
               (unsigned) lba, -r, key);

    return r;
}

int usb_disk_flush(struct usb_disk *d)
{
    const uint8_t cmd[10] = { SYNCHRONIZE_CACHE };
    int key, r;

    if (d->no_flush)
        return 0;
    r = command(d->storage, d->lun, cmd, sizeof(cmd), NULL, 0, 0, &key);
    /* Most sticks have no memory of their own, and don't know the command */
    if (r && key == SENSE_ILLEGAL) {
        d->no_flush = 1;
        r = 0;
    }

    return r;
}

void usb_disk_free(struct usb_disk *d)
{
    put(d->storage);
    kfree(d);
}

/* Until the disk is ready: some need seconds. 0 or -errno */
static int wait_ready(struct storage *s, uint8_t lun)
{
    const uint8_t cmd[6] = { TEST_UNIT_READY };

    for (int i = 0; i < READY_TRIES && !s->dev->gone; i++) {
        uint8_t asc = 0;
        size_t done;
        int r = transport(s, lun, cmd, sizeof(cmd), NULL, 0, 0, &done);

        if (r == 0)
            return 0;
        /* A card reader without a card */
        if (r == 1 && sense(s, lun, &asc) == SENSE_NOT_READY && asc == ASC_NO_MEDIUM)
            return -ENODEV;
        usb_msleep(100);
    }

    return -ETIMEDOUT;
}

/* "Vendor  Product         " without the blanks in excess */
static void read_model(const uint8_t *inquiry, char *model)
{
    size_t n = 0;

    for (int i = 8; i < 32; i++) {
        char c = inquiry[i] > ' ' && inquiry[i] < 0x7F ? (char) inquiry[i] : ' ';

        if (c != ' ' || (n > 0 && model[n - 1] != ' '))
            model[n++] = c;
    }
    model[n] = '\0';
}

static void add_lun(struct storage *s, uint8_t lun)
{
    const uint8_t inquiry[6] = { INQUIRY, 0, 0, 0, 36, 0 }, capacity[10] = { READ_CAPACITY };
    struct disk disk = { .type = USB_DRIVE };
    struct usb_disk *d;
    char model[32];
    uint32_t last, size;
    size_t done;
    int r, key;

    memset(s->reply, 0, sizeof(s->reply));
    r = transport(s, lun, inquiry, sizeof(inquiry), s->reply, 36, 1, &done);
    /* Type 0: a disk, not a CD */
    if (r || (s->reply[0] & 0x1F) != 0)
        return;
    read_model(s->reply, model);
    if (wait_ready(s, lun))
        return;
    memset(s->reply, 0, sizeof(s->reply));
    r = command(s, lun, capacity, sizeof(capacity), s->reply, 8, 1, &key);
    /* Eight bytes that make sense, and a count that says they aren't there */
    if (r && be32(s->reply + 4) == BLK_SECTOR && s->csw.residue != 0) {
        s->bad_residue = 1;
        r = command(s, lun, capacity, sizeof(capacity), s->reply, 8, 1, &key);
    }
    if (r) {
        printk("usb: %s: can't read its size (error %d)\n", s->dev->name, -r);
        return;
    }
    last = be32(s->reply);
    size = be32(s->reply + 4);
    if (size != BLK_SECTOR) {
        printk("usb: %s: sectors of %u bytes are not supported\n", s->dev->name, (unsigned) size);
        return;
    }

    d = kcalloc(1, sizeof(*d));
    if (d == NULL)
        return;
    d->storage = s;
    d->lun = lun;
    s->refs++;
    disk.drive_ptr = d;
    /* Of one with more than 2 TiB, what these commands reach */
    r = blk_add_usb(&disk, last == 0xFFFFFFFFu ? last : last + 1, model);
    if (r) {
        printk("usb: %s: %s\n", s->dev->name, r == -ENOSPC ? "too many disks" : "not usable");
        usb_disk_free(d);
        return;
    }
    s->luns[lun] = d;
}

static int storage_probe(struct usb_dev *dev, const struct usb_interface *iface, void **priv)
{
    struct storage *s;
    uint8_t max = 0;

    if (iface->class != USB_CLASS_STORAGE || iface->subclass != SUBCLASS_SCSI || iface->protocol != PROTOCOL_BULK_ONLY)
        return -ENODEV;
    s = kcalloc(1, sizeof(*s));
    if (s == NULL)
        return -ENOMEM;
    s->dev = dev;
    s->iface = iface->number;
    s->refs = 1;
    if (usb_bulk_open(dev, iface, USB_IN, &s->in) || usb_bulk_open(dev, iface, 0, &s->out)) {
        kfree(s);
        return -EINVAL;
    }
    /* Those with a single disk may refuse to answer */
    if (usb_control(dev, USB_IN | USB_CLASS | USB_INTERFACE, GET_MAX_LUN, 0, s->iface, &max, 1) != 1 || max > 15)
        max = 0;
    *priv = s;
    for (int lun = 0; lun <= max && lun < LUNS_MAX; lun++)
        add_lun(s, (uint8_t) lun);

    return 0;
}

static void storage_remove(struct usb_dev *dev, void *priv)
{
    struct storage *s = priv;

    (void) dev;
    s->gone = 1;
    for (int i = 0; i < LUNS_MAX; i++)
        if (s->luns[i] != NULL)
            blk_remove(s->luns[i]);
    put(s);
}

const struct usb_driver storage_driver = { "storage", storage_probe, storage_remove };
