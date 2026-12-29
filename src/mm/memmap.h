#ifndef MM_MEMMAP_H
#define MM_MEMMAP_H

#include <include/def.h>

/*
 * What the boot loader left in low memory: the memory map of the BIOS, and the
 * first sector of the disk it started from.
 */

/* Reads both, before anything else uses that memory. Returns the end of the RAM below 4 GiB */
uint32_t memmap_init(void);
/* All the RAM, in MiB */
uint32_t memmap_total(void);
/* Calls fn for each range of physical addresses that is (usable != 0) or isn't RAM free for us */
void memmap_for_each(int usable, void (*fn)(uint32_t start, uint32_t end));

/* From the signature of the disk to the end of its first sector: different on each disk */
#define BOOT_RECORD_OFFSET  440
#define BOOT_RECORD_SIZE    72
/* That of the disk of the boot loader; NULL if it was another loader */
const uint8_t *memmap_boot_record(void);

#endif
