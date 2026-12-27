#include <fs/disk.h>
#include <mm/kheap.h>
#include <drivers/ata.h>
#include <drivers/pci.h>
#include <libs/print.h>

#define BYTES_TO_LONG(B, OFF) ((uint32_t) (B)[OFF] | ((uint32_t) (B)[(OFF) + 1] << 8) | \
                               ((uint32_t) (B)[(OFF) + 2] << 16) | ((uint32_t) (B)[(OFF) + 3] << 24))

disk_status disk_read(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff) {
    switch (disk->type) {
        case ATA_DRIVE:
        if (ata_drive_read((struct ata_drive *) disk->drive_ptr, n, lba + disk->part_offset, buff))
            return DISK_ERROR;
        break;
    }

    return DISK_SUCCESS;
}

disk_status disk_write(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff) {
    switch (disk->type) {
        case ATA_DRIVE:
        if (ata_drive_write((struct ata_drive *) disk->drive_ptr, n, lba + disk->part_offset, buff))
            return DISK_ERROR;
        break;
    }

    return DISK_SUCCESS;
}

disk_status disk_set_offset(struct disk *disk, uint8_t part_type) {
    uint8_t first_sector[ATA_SECTOR_SIZE];

    if (disk_read(disk, 1, 0, first_sector))
        return DISK_ERROR;
    for (int i = 0; i < PART_NUM; i++) {
        int part_entry_start = MBR_START + (i * MBR_ENTRY_SIZE);
        if (first_sector[part_entry_start + PART_TYPE_OFFSET] == part_type) {
            disk->part_offset = BYTES_TO_LONG(first_sector, part_entry_start + PART_START_OFFSET);
            return DISK_SUCCESS;
        }
    }
    return DISK_SUCCESS;
}

#define IDE_MAX 8

struct ide_list {
    struct pci_func ide[IDE_MAX];
    int n;
};

static void add_ide(const struct pci_func *f, void *arg)
{
    struct ide_list *list = arg;

    if (list->n < IDE_MAX)
        list->ide[list->n++] = *f;
}

/*
 * The first disk of the IDE controllers. The one of the chipset is usually not function 0 of its
 * device. Controllers added to the machine come after it and take the same ports, so the last goes
 * first; if DMA doesn't work with it, another one may be the owner of the ports.
 */
static struct ata_drive *find_ata_drive(void)
{
    struct ide_list list = { .n = 0 };

    pci_find_class(IDE_CLASSCODE, IDE_SUBCLASS, add_ide, &list);
    for (int place = 0; place < 4; place++) {
        struct ata_drive *slow = NULL;

        for (int n = list.n - 1; n >= 0; n--) {
            struct ata_drive *drive = ata_drive_init((uint8_t) (place / 2), (uint8_t) (place % 2), &list.ide[n]);

            if (drive == NULL)
                continue;
            if (drive->channel->bus_master != 0) {
                if (slow != NULL)
                    ata_drive_fini(slow);
                return drive;
            }
            if (slow == NULL)
                slow = drive;
            else
                ata_drive_fini(drive);
        }
        if (slow != NULL) {
            printk("ata: no DMA, the disk will be slow\n");
            return slow;
        }
    }

    return NULL;
}

struct disk *disk_init(disk_type type) {
    struct disk *disk = kalloc(sizeof(*disk));
    if (disk == NULL)
        return NULL;

    disk->type = type;
    disk->part_offset = 0;
    switch (type) {
        case ATA_DRIVE:
        disk->drive_ptr = find_ata_drive();
        break;
    }
    if (disk->drive_ptr == NULL) {
        kfree(disk);
        return NULL;
    }
    return disk;
}

void disk_fini(struct disk *disk)
{
    switch (disk->type) {
        case ATA_DRIVE:
        ata_drive_fini((struct ata_drive *)disk->drive_ptr);
        break;
    }
    kfree(disk);
}