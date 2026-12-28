#include <fs/disk.h>
#include <drivers/ata.h>
#include <drivers/pci.h>
#include <drivers/usb/storage.h>
#include <libs/print.h>
#include <butos/errno.h>

static disk_status access(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff, int write)
{
    int failed = 1;

    lba += disk->part_offset;
    switch (disk->type) {
    case ATA_DRIVE:
        failed = write ? ata_drive_write(disk->drive_ptr, n, lba, buff) : ata_drive_read(disk->drive_ptr, n, lba, buff);
        break;
    case USB_DRIVE:
        failed = usb_disk_access(disk->drive_ptr, n, lba, buff, write);
        break;
    }

    return failed ? DISK_ERROR : DISK_SUCCESS;
}

disk_status disk_read(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff)
{
    return access(disk, n, lba, buff, 0);
}

disk_status disk_write(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff)
{
    return access(disk, n, lba, buff, 1);
}

disk_status disk_flush(struct disk *disk)
{
    /* The ATA driver does it after every write */
    if (disk->type == USB_DRIVE && usb_disk_flush(disk->drive_ptr))
        return DISK_ERROR;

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
 * The IDE controller of the chipset is usually not function 0 of its device. Controllers added to
 * the machine come after it and take the same ports, so the last goes first; if DMA doesn't work
 * with it, another one may be the owner of the ports.
 */
int disk_find_ata(struct disk *disk, int place)
{
    struct ide_list list = { .n = 0 };
    struct ata_drive *slow = NULL;

    pci_find_class(IDE_CLASSCODE, IDE_SUBCLASS, add_ide, &list);
    disk->type = ATA_DRIVE;
    disk->part_offset = 0;
    for (int n = list.n - 1; n >= 0; n--) {
        struct ata_drive *drive = ata_drive_init((uint8_t) (place / 2), (uint8_t) (place % 2), &list.ide[n]);

        if (drive == NULL)
            continue;
        if (drive->channel->bus_master != 0) {
            if (slow != NULL)
                ata_drive_fini(slow);
            disk->drive_ptr = drive;
            return 0;
        }
        if (slow == NULL)
            slow = drive;
        else
            ata_drive_fini(drive);
    }
    if (slow == NULL)
        return -ENODEV;
    printk("ata: no DMA, the disk will be slow\n");
    disk->drive_ptr = slow;

    return 0;
}

void disk_fini(struct disk *disk)
{
    switch (disk->type) {
    case ATA_DRIVE:
        ata_drive_fini(disk->drive_ptr);
        break;
    case USB_DRIVE:
        usb_disk_free(disk->drive_ptr);
        break;
    }
    disk->drive_ptr = NULL;
}
