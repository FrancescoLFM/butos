#ifndef MM_KHEAP_H
#define MM_KHEAP_H

#include <include/def.h>

/*
 * Kernel heap: first-fit free list (address ordered, neighbours coalesced)
 * over arenas taken from the frame allocator, so it grows with the RAM.
 * Blocks are 16-byte aligned.
 */

void kheap_init(void);
void *kalloc(size_t size);
void *aligned_kalloc(size_t alignment, size_t size);
void kfree(void *ptr);
void *kcalloc(size_t nmemb, size_t size);
void *krealloc(void *ptr, size_t size);
/* Bytes handed out and not freed yet (headers included) */
size_t kheap_used(void);

#endif
