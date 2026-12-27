#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <libs/string.h>

#define HDR             16
#define MIN_BLOCK       32
#define ARENA_PAGES     64
#define MAGIC_USED      0xB10CA11Cu
#define MAGIC_FREE      0xF4EEB10Cu

struct block {
    uint32_t size;          /* whole block, header included */
    uint32_t magic;
    struct block *next;     /* free blocks only */
    uint32_t pad;
};

static struct block *free_list;
static size_t used_bytes;

/* Puts a block back in the address-ordered free list, merging it with its neighbours */
static void free_insert(struct block *blk)
{
    struct block *prev = NULL, *cur = free_list;

    blk->magic = MAGIC_FREE;
    while (cur != NULL && cur < blk) {
        prev = cur;
        cur = cur->next;
    }
    blk->next = cur;
    if (prev != NULL)
        prev->next = blk;
    else
        free_list = blk;

    if (cur != NULL && (uint8_t *) blk + blk->size == (uint8_t *) cur) {
        blk->size += cur->size;
        blk->next = cur->next;
        cur->magic = 0;
    }
    if (prev != NULL && (uint8_t *) prev + prev->size == (uint8_t *) blk) {
        prev->size += blk->size;
        prev->next = blk->next;
        blk->magic = 0;
    }
}

static int heap_grow(size_t need)
{
    size_t pages = ALIGN_UP(need, PAGE_SIZE) / PAGE_SIZE;
    uintptr_t frame;
    struct block *blk;

    if (pages < ARENA_PAGES)
        pages = ARENA_PAGES;
    frame = pmm_alloc_contig(pages);
    if (frame == 0 && pages > ALIGN_UP(need, PAGE_SIZE) / PAGE_SIZE) {
        pages = ALIGN_UP(need, PAGE_SIZE) / PAGE_SIZE;
        frame = pmm_alloc_contig(pages);
    }
    if (frame == 0)
        return -1;
    blk = phys_to_virt(frame);
    /* Not for whoever allocates: see thread_alloc about frames that had code */
    memset(blk, 0, pages * PAGE_SIZE);
    blk->size = pages * PAGE_SIZE;
    free_insert(blk);

    return 0;
}

void kheap_init(void)
{
    free_list = NULL;
    used_bytes = 0;
}

/* Allocates from the free block blk (prev precedes it in the list) a block starting at
   start (inside blk, leaving either nothing or at least MIN_BLOCK before it) of size bytes */
static void *carve(struct block *prev, struct block *blk, uint8_t *start, size_t size)
{
    uint8_t *blk_end = (uint8_t *) blk + blk->size;
    struct block *next = blk->next;
    struct block *used = (struct block *) start;
    size_t tail = (size_t) (blk_end - (start + size));

    if (tail < MIN_BLOCK) {
        size += tail;
        tail = 0;
    }
    /* Unlink blk, then give back what is left on either side */
    if (prev != NULL)
        prev->next = next;
    else
        free_list = next;
    if ((uint8_t *) blk < start) {
        blk->size = (uint32_t) (start - (uint8_t *) blk);
        free_insert(blk);
    }
    if (tail) {
        struct block *rest = (struct block *) (start + size);
        rest->size = (uint32_t) tail;
        free_insert(rest);
    }
    used->size = (uint32_t) size;
    used->magic = MAGIC_USED;
    used_bytes += size;

    return start + HDR;
}

static void *heap_alloc(size_t alignment, size_t size)
{
    size_t need = ALIGN_UP(size + HDR, 16);
    struct block *prev, *blk;
    uint8_t *start;

    if (need < MIN_BLOCK)
        need = MIN_BLOCK;
    for (int attempt = 0; attempt < 2; attempt++) {
        for (prev = NULL, blk = free_list; blk != NULL; prev = blk, blk = blk->next) {
            start = (uint8_t *) blk;
            if (alignment > 16 && ((uintptr_t) start + HDR) % alignment) {
                start = (uint8_t *) ALIGN_UP((uintptr_t) blk + HDR + MIN_BLOCK, alignment) - HDR;
            }
            if (start + need <= (uint8_t *) blk + blk->size)
                return carve(prev, blk, start, need);
        }
        if (heap_grow(need + (alignment > 16 ? alignment + MIN_BLOCK : 0)))
            return NULL;
    }

    return NULL;
}

void *kalloc(size_t size)
{
    uint32_t flags = irq_save();
    void *ptr = heap_alloc(16, size);

    irq_restore(flags);
    return ptr;
}

void *aligned_kalloc(size_t alignment, size_t size)
{
    uint32_t flags = irq_save();
    void *ptr = heap_alloc(alignment, size);

    irq_restore(flags);
    return ptr;
}

void kfree(void *ptr)
{
    struct block *blk;
    uint32_t flags;

    if (ptr == NULL)
        return;
    blk = (struct block *) ((uint8_t *) ptr - HDR);
    if (blk->magic != MAGIC_USED)
        panic("kfree: bad pointer %p (magic 0x%x)", ptr, blk->magic);
    flags = irq_save();
    used_bytes -= blk->size;
    free_insert(blk);
    irq_restore(flags);
}

void *kcalloc(size_t nmemb, size_t size)
{
    void *ptr;

    if (size && nmemb > (size_t) -1 / size)
        return NULL;
    ptr = kalloc(nmemb * size);
    if (ptr != NULL)
        memset(ptr, 0, nmemb * size);

    return ptr;
}

void *krealloc(void *ptr, size_t size)
{
    struct block *blk;
    size_t usable;
    void *new_ptr;

    if (ptr == NULL)
        return kalloc(size);
    if (size == 0) {
        kfree(ptr);
        return NULL;
    }
    blk = (struct block *) ((uint8_t *) ptr - HDR);
    if (blk->magic != MAGIC_USED)
        panic("krealloc: bad pointer %p", ptr);
    usable = blk->size - HDR;
    if (usable >= size)
        return ptr;
    new_ptr = kalloc(size);
    if (new_ptr == NULL)
        return NULL;
    memcpy(new_ptr, ptr, usable);
    kfree(ptr);

    return new_ptr;
}

size_t kheap_used(void)
{
    return used_bytes;
}
