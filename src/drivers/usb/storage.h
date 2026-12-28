#ifndef DRIVERS_USB_STORAGE_H
#define DRIVERS_USB_STORAGE_H

#include <include/def.h>

/* USB disks, for fs/disk.c. They don't sleep. 0 or -errno; buf is contiguous in physical memory */

struct usb_disk;

/* n sectors of 512 bytes, up to 128 */
int usb_disk_access(struct usb_disk *, uint32_t n, uint32_t lba, void *buf, int write);
/* Has it write what it keeps in its own memory */
int usb_disk_flush(struct usb_disk *);
void usb_disk_free(struct usb_disk *);

#endif
