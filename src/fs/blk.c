#include <fs/blk.h>
#include <drivers/ata.h>
#include <mm/kheap.h>
#include <mm/memmap.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>

#define MBR_SIGNATURE_OFF   510
#define ATA_MAJOR           3
#define SCSI_MAJOR          8

static struct blk_device devices[BLK_MAX];
/* Index of the whole disk that the computer started from, -1: not found (yet) */
static int boot_disk = -1;

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

/* ATA strings come with trailing blanks */
static void copy_model(char *dst, const char *src, size_t size)
{
    size_t len;

    strncpy(dst, src, size - 1);
    dst[size - 1] = '\0';
    len = strlen(dst);
    while (len > 0 && dst[len - 1] == ' ')
        dst[--len] = '\0';
}

/* The first sector of a filesystem without partitions ends like that of a disk that has them */
static int table_valid(const uint8_t *mbr, uint32_t sectors)
{
    if (mbr[MBR_SIGNATURE_OFF] != 0x55 || mbr[MBR_SIGNATURE_OFF + 1] != 0xAA)
        return 0;
    for (int i = 0; i < PART_NUM; i++) {
        const uint8_t *e = mbr + MBR_START + i * MBR_ENTRY_SIZE;

        if ((e[0] & 0x7F) != 0 || (e[PART_TYPE_OFFSET] != 0 && le32(e + PART_START_OFFSET) >= sectors))
            return 0;
    }

    return 1;
}

/* Fills the slots of a disk, from first on, which are free */
static int add_disk(int first, const struct disk *whole, uint32_t sectors, const char *model)
{
    struct blk_device *disk = &devices[first];
    const uint8_t *boot = memmap_boot_record();
    uint8_t *mbr = kalloc(BLK_SECTOR);
    uint32_t end = 0;

    if (mbr == NULL)
        return -ENOMEM;
    if (disk_read((struct disk *) whole, 1, 0, mbr)) {
        printk("%s: can't read the first sector\n", disk->name);
        kfree(mbr);
        return -EIO;
    }
    disk->disk = *whole;
    disk->start = 0;
    disk->type = 0;
    copy_model(disk->model, model, sizeof(disk->model));
    if (table_valid(mbr, whole->type == ATA_DRIVE ? 0xFFFFFFFFu : sectors)) {
        for (int i = 0; i < PART_NUM; i++) {
            const uint8_t *e = mbr + MBR_START + i * MBR_ENTRY_SIZE;
            struct blk_device *b = disk + 1 + i;

            if (e[PART_TYPE_OFFSET] == 0 || le32(e + PART_COUNT_OFFSET) == 0)
                continue;
            b->start = le32(e + PART_START_OFFSET);
            b->sectors = le32(e + PART_COUNT_OFFSET);
            b->disk = *whole;
            b->disk.part_offset = b->start;
            b->type = e[PART_TYPE_OFFSET];
            b->present = 1;
            if (b->start + b->sectors > end)
                end = b->start + b->sectors;
        }
    }
    /* IDENTIFY's sector count, unless it doesn't even cover the partitions */
    disk->sectors = whole->type == ATA_DRIVE ? MAX(sectors, end) : sectors;
    disk->present = 1;
    if (boot_disk < 0 && boot != NULL && !memcmp(mbr + BOOT_RECORD_OFFSET, boot, BOOT_RECORD_SIZE))
        boot_disk = first;
    kfree(mbr);
    printk("%s: %s, %u MiB%s\n", disk->name, disk->model, (unsigned) (disk->sectors >> 11),
           boot_disk == first ? ", started from here" : "");

    return 0;
}

void blk_init(void)
{
    int n = 0;

    for (int i = 0; i < BLK_MAX; i++) {
        struct blk_device *b = &devices[i];
        int disk = i / BLK_PER_DISK, part = i % BLK_PER_DISK, usb = disk >= BLK_ATA_DISKS;

        if (usb)
            disk -= BLK_ATA_DISKS;
        ksnprintf(b->name, sizeof(b->name), "%cd%c", usb ? 's' : 'h', 'a' + disk);
        if (part > 0)
            ksnprintf(b->name + 3, sizeof(b->name) - 3, "%d", part);
        b->rdev = usb ? SCSI_MAJOR << 8 | (uint32_t) (disk * 16 + part) : ATA_MAJOR << 8 | (uint32_t) (disk * 64 + part);
    }
    for (int place = 0; place < BLK_ATA_DISKS; place++) {
        struct disk whole;
        struct ata_drive_info *ident;

        if (disk_find_ata(&whole, place))
            continue;
        ident = ((struct ata_drive *) whole.drive_ptr)->ident;
        if (add_disk(n * BLK_PER_DISK, &whole, ident->max_lba, ident->model))
            disk_fini(&whole);
        else
            n++;
    }
}

int blk_add_usb(const struct disk *whole, uint32_t sectors, const char *model)
{
    for (int first = BLK_ATA_DISKS * BLK_PER_DISK; first < BLK_MAX; first += BLK_PER_DISK) {
        int busy = 0;

        for (int i = first; i < first + BLK_PER_DISK; i++)
            busy |= devices[i].present || devices[i].mounted || devices[i].opens > 0;
        if (busy)
            continue;
        /* What was here before */
        if (devices[first].disk.drive_ptr != NULL)
            disk_fini(&devices[first].disk);
        return add_disk(first, whole, sectors, model);
    }

    return -ENOSPC;
}

void blk_remove(const void *drive_ptr)
{
    for (int i = 0; i < BLK_MAX; i++)
        if (devices[i].present && devices[i].disk.drive_ptr == drive_ptr) {
            devices[i].present = 0;
            if (devices[i].mounted)
                printk("%s: unplugged while it was mounted\n", devices[i].name);
        }
}

struct blk_device *blk_at(int index)
{
    return &devices[index];
}

struct blk_device *blk_find(const char *name)
{
    if (!strncmp(name, "/dev/", 5))
        name += 5;
    for (int i = 0; i < BLK_MAX; i++)
        if (devices[i].present && !strcmp(devices[i].name, name))
            return &devices[i];

    return NULL;
}

struct blk_device *blk_root_partition(void)
{
    int known = memmap_boot_record() != NULL;

    /* Better none than the wrong one: the other disks may belong to another system */
    if (known && boot_disk < 0)
        return NULL;
    for (int i = known ? boot_disk : 0; i < (known ? boot_disk + BLK_PER_DISK : BLK_MAX); i++)
        if (devices[i].present && (devices[i].type == BLK_LINUX_TYPE || devices[i].type == BLK_FAT32_LBA_TYPE ||
                                   devices[i].type == BLK_FAT32_CHS_TYPE))
            return &devices[i];

    return NULL;
}

int blk_root_found(void)
{
    return blk_root_partition() != NULL;
}

static int blk_io(struct blk_device *b, uint32_t lba, uint32_t count, void *buf, int write)
{
    uint8_t *p = buf;

    if (lba > b->sectors || count > b->sectors - lba)
        return -EIO;
    while (count > 0) {
        uint8_t n = (uint8_t) MIN(count, 128);
        disk_status st = write ? disk_write(&b->disk, n, lba, p) : disk_read(&b->disk, n, lba, p);

        if (st != DISK_SUCCESS)
            return -EIO;
        lba += n;
        count -= n;
        p += (size_t) n * BLK_SECTOR;
    }

    return 0;
}

int blk_read(struct blk_device *b, uint32_t lba, uint32_t count, void *buf)
{
    return blk_io(b, lba, count, buf, 0);
}

int blk_write(struct blk_device *b, uint32_t lba, uint32_t count, const void *buf)
{
    return blk_io(b, lba, count, (void *) buf, 1);
}

int blk_flush(struct blk_device *b)
{
    return disk_flush(&b->disk) == DISK_SUCCESS ? 0 : -EIO;
}
