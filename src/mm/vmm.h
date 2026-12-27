#ifndef MM_VMM_H
#define MM_VMM_H

#include <include/def.h>
#include <mm/vmobj.h>

/*
 * Virtual memory layout (doc/design.md):
 *   0x00000000-0x003FFFFF  never mapped (NULL guard)
 *   0x00400000-0xBFFFFFFF  user: image, brk heap, mmap area (below USER_MMAP_TOP), stack
 *   0xC0000000-0xEFFFFFFF  kernel direct map of the RAM: virt = phys + KERNEL_BASE
 *   0xF0000000-0xFFBFFFFF  device registers and memory (vmm_map_mmio, vmm_map_wc)
 */

#define KERNEL_BASE         0xC0000000u
#define KERNEL_PHYS_LOAD    0x00100000u
#define DIRECT_MAP_SIZE     (768u * 1024 * 1024)
#define MMIO_BASE           0xF0000000u
#define MMIO_END            0xFFC00000u
#define USER_START          0x00400000u
#define USER_END            0xC0000000u
#define USER_STACK_TOP      0xC0000000u
#define USER_STACK_MAX      (8u * 1024 * 1024)
#define USER_MMAP_TOP       0xB0000000u

#define PTE_P       0x001
#define PTE_W       0x002
#define PTE_U       0x004
#define PTE_PWT     0x008
#define PTE_PCD     0x010
#define PTE_D       0x040       /* set by the CPU at the first write */
#define PTE_PS      0x080
#define PTE_G       0x100
#define PTE_DEVICE  0x200       /* free for software: the frame isn't RAM of the pmm */
#define PTE_SHARED  0x400       /* same: page of a shared region, never copied on write */
/* Write-combining: vmm_init loads that type in entry 1 of the PAT */
#define PTE_WC      PTE_PWT

/* VMA protection bits are PROT_READ/WRITE/EXEC from <butos/mman.h> */
enum vma_kind {
    VMA_IMAGE,      /* ELF segment: pages of the file, then demand zero */
    VMA_HEAP,       /* brk area, demand zero */
    VMA_STACK,      /* demand zero, the top USER_STACK_MAX bytes */
    VMA_MMAP,       /* mmap: demand zero, or the pages of an object */
    VMA_DEVICE,     /* device memory, shared with the children */
};

struct vma {
    uintptr_t start, end;   /* page aligned, end exclusive */
    uint32_t prot;
    enum vma_kind kind;
    uint32_t maxprot;       /* what mprotect may give */
    uintptr_t phys;         /* VMA_DEVICE: physical address of start */
    int text;               /* segment of a program: the file can't be written meanwhile */
    int shared;             /* MAP_SHARED: writes go to the object, else to a copy */
    struct vmobj *obj;      /* what it maps (mm/vmobj.h), NULL: private zeroed memory */
    uint32_t pgoff;         /* page of the object at start */
    struct vma *obj_next;   /* other regions of the object */
    struct mm *mm;
    struct vma *next;       /* sorted by address */
};

/*
 * A user address space. Frames are shared by reference counts (mm/pmm.h): a
 * writable private page used by someone else too (after a fork, or a page of
 * a file) is mapped read-only and copied by the fault of the first write.
 */
struct mm {
    uint32_t *pgdir;        /* direct-mapped virtual address */
    uintptr_t pgdir_phys;
    struct vma *vmas;
    uintptr_t brk_start;    /* end of the image, page aligned */
    uintptr_t brk;          /* current break (not aligned) */
    size_t resident;        /* user pages mapped */
};

static force_inline void *phys_to_virt(uintptr_t phys)
{
    return (void *) (phys + KERNEL_BASE);
}

static force_inline uintptr_t virt_to_phys(const void *virt)
{
    return (uintptr_t) virt - KERNEL_BASE;
}

/* Builds the kernel page directory (direct map of mem_bytes with 4 MiB global pages) and loads it */
void vmm_init(uint32_t mem_bytes);
/* Physical address of the kernel page directory */
uintptr_t vmm_kernel_pgdir(void);

/* Maps device registers uncached, NULL if there is no room. Only at boot, before the first
   process: address spaces copy the kernel page directory when they are created */
volatile void *vmm_map_mmio(uintptr_t phys, size_t size);
/* Same for memory (a frame buffer): writes are combined, reads aren't cached */
volatile void *vmm_map_wc(uintptr_t phys, size_t size);
/* Identity maps the first 4 MiB in the kernel page directory, for arch/bios.c */
void vmm_map_low(int on);

struct mm *mm_create(void);
/* fork: the pages are shared, private ones until somebody writes to them */
struct mm *mm_clone(struct mm *src);
void mm_destroy(struct mm *mm);
/* Loads the page directory of mm (the kernel one if NULL) */
void mm_activate(struct mm *mm);

/* Adds a region (fails with -ENOMEM if it overlaps another one) */
int mm_add_vma(struct mm *mm, uintptr_t start, uintptr_t end, uint32_t prot, enum vma_kind kind);
/* Maps zeroed pages over [start, end) with the protection of their region */
int mm_populate(struct mm *mm, uintptr_t start, uintptr_t end);
/* Copies len bytes into mm at va (mm doesn't need to be active, nor the region writable),
   into pages that are only of mm */
int mm_write(struct mm *mm, uintptr_t va, const void *src, size_t len);
/* Maps a file as part of a program that is being loaded, at [start, end) from page pgoff */
int mm_map_image(struct mm *mm, uintptr_t start, uintptr_t end, uint32_t prot, struct vnode *vp, uint32_t pgoff);
/* Highest free gap of len bytes above the heap and below the stack, 0 if there is none */
uintptr_t mm_find_gap(struct mm *mm, size_t len);
/* Region containing addr, NULL if none */
struct vma *mm_find_vma(struct mm *mm, uintptr_t addr);

/* Demand paging and copy on write: 0 if the fault at addr was resolved, else the signal it deserves */
int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err);

/* System call backends, return the result or -errno */
uintptr_t mm_brk(struct mm *mm, uintptr_t addr);
long mm_mmap(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags);
/* Maps device memory (write-combining). maxprot: the most mprotect may give it */
long mm_mmap_device(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags,
                    uintptr_t phys, uint32_t maxprot);
/* Maps a file from page pgoff (vp NULL: shared anonymous memory), MAP_SHARED or MAP_PRIVATE */
long mm_mmap_object(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags,
                    struct vnode *vp, uint32_t pgoff, uint32_t maxprot);
int mm_munmap(struct mm *mm, uintptr_t addr, size_t len);
int mm_msync(struct mm *mm, uintptr_t addr, size_t len);
int mm_mprotect(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot);

/* For mm/vmobj.c: unmaps [start, end) of v; reports the pages of v written since the last time */
void mm_unmap(struct vma *v, uintptr_t start, uintptr_t end);
void mm_collect_dirty(struct vma *v);

#endif
