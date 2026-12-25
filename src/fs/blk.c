#include <fs/blk.h>
#include <drivers/ata.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <libs/print.h>
#include <butos/errno.h>

#define MBR_SIGNATURE_OFF   510
#define PART_COUNT_OFFSET   0x0C
#define FAT32_CHS_TYPE      0x0B
#define FAT32_LBA_TYPE      0x0C

static struct blk_device devices[BLK_MAX];
static int ndevices;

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

void blk_init(void)
{
    struct disk *whole;
    uint8_t *mbr;
    uint32_t end = 0;

    if (ndevices > 0)
        return;
    whole = disk_init(ATA_DRIVE);
    if (whole == NULL)
        return;
    mbr = kalloc(BLK_SECTOR);
    if (mbr == NULL || disk_read(whole, 1, 0, mbr)) {
        kfree(mbr);
        return;
    }

    memset(devices, 0, sizeof(devices));
    strcpy(devices[0].name, "hda");
    devices[0].disk = whole;
    devices[0].rdev = BLK_MAJOR << 8;
    if (((struct ata_drive *) whole->drive_ptr)->ident != NULL)
        copy_model(devices[0].model, ((struct ata_drive *) whole->drive_ptr)->ident->model,
                   sizeof(devices[0].model));
    ndevices = 1;

    if (mbr[MBR_SIGNATURE_OFF] == 0x55 && mbr[MBR_SIGNATURE_OFF + 1] == 0xAA) {
        for (int i = 0; i < PART_NUM; i++) {
            const uint8_t *e = mbr + MBR_START + i * MBR_ENTRY_SIZE;
            struct blk_device *b = &devices[ndevices];

            if (e[PART_TYPE_OFFSET] == 0 || le32(e + PART_COUNT_OFFSET) == 0)
                continue;
            b->disk = kalloc(sizeof(*b->disk));
            if (b->disk == NULL)
                break;
            *b->disk = *whole;
            b->start = le32(e + PART_START_OFFSET);
            b->sectors = le32(e + PART_COUNT_OFFSET);
            b->disk->part_offset = b->start;
            b->type = e[PART_TYPE_OFFSET];
            b->rdev = (BLK_MAJOR << 8) | (uint32_t) (i + 1);
            ksnprintf(b->name, sizeof(b->name), "hda%d", i + 1);
            if (b->start + b->sectors > end)
                end = b->start + b->sectors;
            ndevices++;
        }
    }
    kfree(mbr);

    /* IDENTIFY's sector count, unless it doesn't even cover the partitions */
    devices[0].sectors = ((struct ata_drive *) whole->drive_ptr)->ident->max_lba;
    if (devices[0].sectors < end)
        devices[0].sectors = end;
}

int blk_count(void)
{
    return ndevices;
}

struct blk_device *blk_at(int index)
{
    return index >= 0 && index < ndevices ? &devices[index] : NULL;
}

struct blk_device *blk_find(const char *name)
{
    if (!strncmp(name, "/dev/", 5))
        name += 5;
    for (int i = 0; i < ndevices; i++)
        if (!strcmp(devices[i].name, name))
            return &devices[i];

    return NULL;
}

struct blk_device *blk_root_partition(void)
{
    for (int i = 1; i < ndevices; i++)
        if (devices[i].type == FAT32_LBA_TYPE || devices[i].type == FAT32_CHS_TYPE)
            return &devices[i];

    return NULL;
}

static int blk_io(struct blk_device *b, uint32_t lba, uint32_t count, void *buf, int write)
{
    uint8_t *p = buf;

    if (lba > b->sectors || count > b->sectors - lba)
        return -EIO;
    while (count > 0) {
        uint8_t n = (uint8_t) MIN(count, 128);
        disk_status st = write ? disk_write(b->disk, n, lba, p) : disk_read(b->disk, n, lba, p);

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
