#ifndef DISK_H
#define DISK_H

#include <include/def.h> 

#define MBR_START           0x1BE
#define PART_TYPE_OFFSET    4
#define PART_START_OFFSET   0x08
#define PART_COUNT_OFFSET   0x0C
#define PART_NUM            4
#define MBR_ENTRY_SIZE      16

typedef enum {
    ATA_DRIVE,
    USB_DRIVE
} disk_type;

typedef enum {
    DISK_SUCCESS,
    DISK_ERROR
} disk_status;

/* Abstract disk interface struct */
struct disk {
    disk_type type;
    uint32_t part_offset;
    void *drive_ptr;            /* struct ata_drive or struct usb_disk */
};

/* None of them sleeps. The buffer is contiguous in physical memory */
disk_status disk_read(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff);
disk_status disk_write(struct disk *disk, uint8_t n, uint32_t lba, uint8_t *buff);
/* What was written is there even if the power goes away */
disk_status disk_flush(struct disk *disk);
/* The ATA disk at that place (0-3: channel * 2 + drive), 0 if there is one */
int disk_find_ata(struct disk *disk, int place);
/* Frees the drive */
void disk_fini(struct disk *disk);

#endif
