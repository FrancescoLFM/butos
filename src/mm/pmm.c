#include <mm/pmm.h>
#include <mm/vmm.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <libs/string.h>

#define MAX_FRAMES  (DIRECT_MAP_SIZE / PAGE_SIZE)

static uint32_t bitmap[MAX_FRAMES / 32];
/* Users of each allocated frame: page tables of several processes, objects (mm/vmobj.c) */
static uint32_t refs[MAX_FRAMES];
static size_t total_frames;
static size_t free_frames;
/* Lowest frame that may be free */
static size_t hint;

static force_inline int frame_used(size_t f)
{
    return bitmap[f / 32] & (1u << (f % 32));
}

static force_inline void frame_set(size_t f)
{
    bitmap[f / 32] |= 1u << (f % 32);
    refs[f] = 1;
}

static force_inline void frame_clear(size_t f)
{
    bitmap[f / 32] &= ~(1u << (f % 32));
}

void pmm_init(uint32_t mem_bytes, uintptr_t kernel_start, uintptr_t kernel_end)
{
    size_t f;

    if (mem_bytes > DIRECT_MAP_SIZE)
        mem_bytes = DIRECT_MAP_SIZE;
    total_frames = mem_bytes / PAGE_SIZE;
    /* Frames past the end of RAM stay marked as used */
    memset(bitmap, 0xFF, sizeof(bitmap));
    for (f = 0; f < total_frames; f++)
        frame_clear(f);
    free_frames = total_frames;

    /* BIOS, VGA, real-mode loader and stage 2 */
    for (f = 0; f < 0x100000 / PAGE_SIZE; f++) {
        frame_set(f);
        free_frames--;
    }
    for (f = kernel_start / PAGE_SIZE; f < ALIGN_UP(kernel_end, PAGE_SIZE) / PAGE_SIZE; f++) {
        if (!frame_used(f)) {
            frame_set(f);
            free_frames--;
        }
    }
    hint = 0;
}

uintptr_t pmm_alloc(void)
{
    uint32_t flags = irq_save();
    size_t f;

    for (f = hint / 32 * 32; f < total_frames; f += 32) {
        if (bitmap[f / 32] == 0xFFFFFFFF)
            continue;
        for (size_t i = f; i < f + 32 && i < total_frames; i++) {
            if (!frame_used(i)) {
                frame_set(i);
                free_frames--;
                hint = i + 1;
                irq_restore(flags);
                return i * PAGE_SIZE;
            }
        }
    }
    irq_restore(flags);

    return 0;
}

uintptr_t pmm_alloc_zero(void)
{
    uintptr_t frame = pmm_alloc();

    if (frame)
        memset(phys_to_virt(frame), 0, PAGE_SIZE);

    return frame;
}

uintptr_t pmm_alloc_contig(size_t n)
{
    uint32_t flags = irq_save();
    size_t run = 0;

    if (n == 1) {
        irq_restore(flags);
        return pmm_alloc();
    }
    for (size_t f = hint; f < total_frames; f++) {
        if (frame_used(f)) {
            run = 0;
            continue;
        }
        if (++run == n) {
            size_t first = f + 1 - n;
            for (size_t i = first; i <= f; i++)
                frame_set(i);
            free_frames -= n;
            irq_restore(flags);
            return first * PAGE_SIZE;
        }
    }
    irq_restore(flags);

    return 0;
}

void pmm_free(uintptr_t frame)
{
    pmm_free_contig(frame, 1);
}

void pmm_free_contig(uintptr_t frame, size_t n)
{
    uint32_t flags = irq_save();
    size_t first = frame / PAGE_SIZE;

    for (size_t f = first; f < first + n; f++) {
        if (f >= total_frames || !frame_used(f))
            panic("pmm_free: frame 0x%x is not allocated", f * PAGE_SIZE);
        if (--refs[f] > 0)
            continue;
        frame_clear(f);
        free_frames++;
        if (f < hint)
            hint = f;
    }
    irq_restore(flags);
}

void pmm_ref(uintptr_t frame)
{
    uint32_t flags = irq_save();

    KASSERT(frame / PAGE_SIZE < total_frames && frame_used(frame / PAGE_SIZE));
    refs[frame / PAGE_SIZE]++;
    irq_restore(flags);
}

uint32_t pmm_refs(uintptr_t frame)
{
    return refs[frame / PAGE_SIZE];
}

size_t pmm_total_frames(void)
{
    return total_frames;
}

size_t pmm_free_frames(void)
{
    return free_frames;
}
