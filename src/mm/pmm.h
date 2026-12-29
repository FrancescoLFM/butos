#ifndef MM_PMM_H
#define MM_PMM_H

#include <include/def.h>

/* Physical frame allocator: one bit per 4 KiB frame of usable RAM */

#define PAGE_SIZE       4096
#define PAGE_SHIFT      12

/* Marks [0, 1 MiB), [kernel_start, kernel_end) and what memmap.h says isn't RAM as used;
   mem_bytes is where the RAM ends */
void pmm_init(uint32_t mem_bytes, uintptr_t kernel_start, uintptr_t kernel_end);
/* Physical address of a free frame, 0 when out of memory */
uintptr_t pmm_alloc(void);
/* Same, zero-filled */
uintptr_t pmm_alloc_zero(void);
/* n physically contiguous frames */
uintptr_t pmm_alloc_contig(size_t n);
/* Frames are allocated with one reference: pmm_ref adds one, pmm_free drops one */
void pmm_ref(uintptr_t frame);
uint32_t pmm_refs(uintptr_t frame);
void pmm_free(uintptr_t frame);
void pmm_free_contig(uintptr_t frame, size_t n);
size_t pmm_total_frames(void);
size_t pmm_free_frames(void);

#endif
