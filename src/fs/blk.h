#ifndef FS_BLK_H
#define FS_BLK_H

#include <include/def.h>
#include <fs/disk.h>

/*
 * Block devices: the disks and the primary partitions of their MBR. hda-hdd
 * are ATA disks, found at boot; sda-sdd USB ones, which come and go. Each has
 * its slots in a table, those of the partitions after that of the whole disk.
 * devfs exposes them as /dev/hda*, procfs lists them in /proc/partitions.
 */

#define BLK_SECTOR      512
#define BLK_ATA_DISKS   4
#define BLK_USB_DISKS   4
#define BLK_PER_DISK    (1 + PART_NUM)
#define BLK_MAX         ((BLK_ATA_DISKS + BLK_USB_DISKS) * BLK_PER_DISK)

/* MBR partition types with a filesystem that can be the root */
#define BLK_FAT32_CHS_TYPE  0x0B
#define BLK_FAT32_LBA_TYPE  0x0C
#define BLK_LINUX_TYPE      0x83        /* ext2 */

struct blk_device {
    char name[8];               /* always there, also in a slot without a device */
    uint32_t rdev;              /* major << 8 | minor, as in Linux */
    int present;
    struct disk disk;           /* I/O relative to the start of the device */
    uint32_t start;             /* first sector on the disk */
    uint32_t sectors;
    uint8_t type;               /* MBR partition type, 0 for the whole disk */
    int mounted;                /* a filesystem uses it */
    int opens;                  /* open files on it */
    char model[41];
};

/* Looks for the ATA disks */
void blk_init(void);
/* A disk that has just been plugged in, with its partitions. From now on *whole is of the table, which
   frees it. 0, or -ENOSPC. */
int blk_add_usb(const struct disk *whole, uint32_t sectors, const char *model);
/* It was unplugged. What uses it gets errors, and its slots stay taken as long as something does */
void blk_remove(const void *drive_ptr);
/* The slots, from 0 to BLK_MAX - 1; look at present */
struct blk_device *blk_at(int index);
/* By name ("hda1") or device path ("/dev/hda1") */
struct blk_device *blk_find(const char *name);
/* The partition to mount on "/": the first with a filesystem known here on the disk that the
   computer started from (memmap_boot_record), of any disk if nobody knows which it is */
struct blk_device *blk_root_partition(void);
int blk_root_found(void);
/* Sector I/O relative to the device: 0 or -EIO */
int blk_read(struct blk_device *b, uint32_t lba, uint32_t count, void *buf);
int blk_write(struct blk_device *b, uint32_t lba, uint32_t count, const void *buf);
int blk_flush(struct blk_device *b);

#endif
