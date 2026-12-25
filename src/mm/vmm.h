#ifndef MM_VMM_H
#define MM_VMM_H

#include <include/def.h>

/*
 * Virtual memory layout (doc/design.md):
 *   0x00000000-0x003FFFFF  never mapped (NULL guard)
 *   0x00400000-0xBFFFFFFF  user: image, brk heap, mmap area (below USER_MMAP_TOP), stack
 *   0xC0000000-0xEFFFFFFF  kernel direct map of the RAM: virt = phys + KERNEL_BASE
 *   0xF0000000-0xFFBFFFFF  device registers (vmm_map_mmio)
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
#define PTE_PS      0x080
#define PTE_G       0x100

/* VMA protection bits are PROT_READ/WRITE/EXEC from <butos/mman.h> */
enum vma_kind {
    VMA_IMAGE,      /* ELF segment, populated at exec */
    VMA_HEAP,       /* brk area, demand zero */
    VMA_STACK,      /* demand zero, the top USER_STACK_MAX bytes */
    VMA_MMAP,       /* anonymous mapping, demand zero */
};

struct vma {
    uintptr_t start, end;   /* page aligned, end exclusive */
    uint32_t prot;
    enum vma_kind kind;
    struct vma *next;       /* sorted by address */
};

/* A user address space */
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

struct mm *mm_create(void);
/* Eager copy of every user page (fork) */
struct mm *mm_clone(struct mm *src);
void mm_destroy(struct mm *mm);
/* Loads the page directory of mm (the kernel one if NULL) */
void mm_activate(struct mm *mm);

/* Adds a region (fails with -ENOMEM if it overlaps another one) */
int mm_add_vma(struct mm *mm, uintptr_t start, uintptr_t end, uint32_t prot, enum vma_kind kind);
/* Maps zeroed pages over [start, end) with the protection of their region */
int mm_populate(struct mm *mm, uintptr_t start, uintptr_t end);
/* Copies len bytes into mm at va (mm doesn't need to be active), populating pages */
int mm_write(struct mm *mm, uintptr_t va, const void *src, size_t len);
/* Region containing addr, NULL if none */
struct vma *mm_find_vma(struct mm *mm, uintptr_t addr);

/* Demand paging: 0 if the fault at addr was resolved */
int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err);

/* System call backends, return the result or -errno */
uintptr_t mm_brk(struct mm *mm, uintptr_t addr);
long mm_mmap(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags);
int mm_munmap(struct mm *mm, uintptr_t addr, size_t len);
int mm_mprotect(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot);

#endif
