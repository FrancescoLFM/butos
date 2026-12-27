#ifndef FS_BLK_H
#define FS_BLK_H

#include <include/def.h>
#include <fs/disk.h>

/*
 * Block devices: the boot disk (hda, from ATA IDENTIFY) and the primary
 * partitions of its MBR (hda1..hda4). The first one with ext2 or FAT32 is
 * mounted on "/". devfs exposes them as /dev/hda*, procfs
 * lists them in /proc/partitions.
 */

#define BLK_SECTOR      512
#define BLK_MAX         5
#define BLK_MAJOR       3

/* MBR partition types with a filesystem that can be the root */
#define BLK_FAT32_CHS_TYPE  0x0B
#define BLK_FAT32_LBA_TYPE  0x0C
#define BLK_LINUX_TYPE      0x83        /* ext2 */

struct blk_device {
    char name[8];
    struct disk *disk;          /* I/O relative to the start of the device */
    uint32_t start;             /* first sector on the disk */
    uint32_t sectors;
    uint8_t type;               /* MBR partition type, 0 for the whole disk */
    uint32_t rdev;              /* BLK_MAJOR << 8 | index */
    int mounted;                /* a filesystem uses it */
    char model[41];
};

/* Probes the ATA disk and its partition table */
void blk_init(void);
int blk_count(void);
struct blk_device *blk_at(int index);
/* By name ("hda1") or device path ("/dev/hda1") */
struct blk_device *blk_find(const char *name);
/* The partition to mount on "/": the first with a filesystem known here */
struct blk_device *blk_root_partition(void);
/* Sector I/O relative to the device: 0 or -EIO */
int blk_read(struct blk_device *b, uint32_t lba, uint32_t count, void *buf);
int blk_write(struct blk_device *b, uint32_t lba, uint32_t count, const void *buf);

#endif
