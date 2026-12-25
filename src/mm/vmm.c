#include <mm/vmm.h>
#include <mm/pmm.h>
#include <mm/kheap.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/mman.h>

#define PDE_INDEX(va)   ((va) >> 22)
#define PTE_INDEX(va)   (((va) >> 12) & 0x3FF)
#define KERNEL_PDE      PDE_INDEX(KERNEL_BASE)
#define LARGE_PAGE      0x400000u

static uint32_t kernel_pgdir[1024] __aligned(PAGE_SIZE);

void vmm_init(uint32_t mem_bytes)
{
    uint32_t pages;

    if (mem_bytes > DIRECT_MAP_SIZE)
        mem_bytes = DIRECT_MAP_SIZE;
    pages = ALIGN_UP(mem_bytes, LARGE_PAGE) / LARGE_PAGE;

    memset(kernel_pgdir, 0, sizeof(kernel_pgdir));
    for (uint32_t i = 0; i < pages; i++)
        kernel_pgdir[KERNEL_PDE + i] = (i * LARGE_PAGE) | PTE_P | PTE_W | PTE_PS | PTE_G;

    write_cr4(read_cr4() | CR4_PSE | CR4_PGE);
    write_cr3(virt_to_phys(kernel_pgdir));
    /* The kernel must fault when writing to read-only user pages (copy_to_user) */
    write_cr0(read_cr0() | CR0_WP);
}

uintptr_t vmm_kernel_pgdir(void)
{
    return virt_to_phys(kernel_pgdir);
}

volatile void *vmm_map_mmio(uintptr_t phys, size_t size)
{
    static uintptr_t next = MMIO_BASE;
    uintptr_t base = ALIGN_DOWN(phys, LARGE_PAGE), va = next;
    size_t pages = (phys - base + size + LARGE_PAGE - 1) / LARGE_PAGE;

    if (pages > (MMIO_END - next) / LARGE_PAGE)
        return NULL;
    for (size_t i = 0; i < pages; i++) {
        kernel_pgdir[PDE_INDEX(next)] = (base + i * LARGE_PAGE) | PTE_P | PTE_W | PTE_PWT | PTE_PCD |
                                        PTE_PS | PTE_G;
        invlpg(next);
        next += LARGE_PAGE;
    }

    return (volatile void *) (va + (phys - base));
}

static int mm_is_active(struct mm *mm)
{
    return read_cr3() == mm->pgdir_phys;
}

/* Page table entry of va, allocating the page table if create is set */
static uint32_t *mm_pte(struct mm *mm, uintptr_t va, int create)
{
    uint32_t *pde = &mm->pgdir[PDE_INDEX(va)];
    uintptr_t table;

    if (!(*pde & PTE_P)) {
        if (!create)
            return NULL;
        table = pmm_alloc_zero();
        if (table == 0)
            return NULL;
        *pde = table | PTE_P | PTE_W | PTE_U;
    }

    return (uint32_t *) phys_to_virt(*pde & ~0xFFFu) + PTE_INDEX(va);
}

static uint32_t prot_flags(uint32_t prot)
{
    return PTE_P | PTE_U | ((prot & PROT_WRITE) ? PTE_W : 0);
}

static int mm_map(struct mm *mm, uintptr_t va, uintptr_t frame, uint32_t flags)
{
    uint32_t *pte = mm_pte(mm, va, 1);

    if (pte == NULL)
        return -ENOMEM;
    *pte = frame | flags;
    mm->resident++;
    if (mm_is_active(mm))
        invlpg(va);

    return 0;
}

static void mm_unmap_range(struct mm *mm, uintptr_t start, uintptr_t end)
{
    int active = mm_is_active(mm);

    for (uintptr_t va = start; va < end; va += PAGE_SIZE) {
        uint32_t *pte = mm_pte(mm, va, 0);

        if (pte == NULL) {
            /* Skip the rest of a missing page table */
            va = ALIGN_DOWN(va, LARGE_PAGE) + LARGE_PAGE - PAGE_SIZE;
            continue;
        }
        if (*pte & PTE_P) {
            pmm_free(*pte & ~0xFFFu);
            mm->resident--;
        }
        *pte = 0;
        if (active)
            invlpg(va);
    }
}

struct mm *mm_create(void)
{
    struct mm *mm = kcalloc(1, sizeof(*mm));

    if (mm == NULL)
        return NULL;
    mm->pgdir_phys = pmm_alloc_zero();
    if (mm->pgdir_phys == 0) {
        kfree(mm);
        return NULL;
    }
    mm->pgdir = phys_to_virt(mm->pgdir_phys);
    /* The direct map never changes after boot: sharing the kernel PDEs by copy is enough */
    memcpy(&mm->pgdir[KERNEL_PDE], &kernel_pgdir[KERNEL_PDE], (1024 - KERNEL_PDE) * sizeof(uint32_t));

    return mm;
}

static void vma_free_all(struct vma *v)
{
    while (v != NULL) {
        struct vma *next = v->next;
        kfree(v);
        v = next;
    }
}

void mm_destroy(struct mm *mm)
{
    if (mm == NULL)
        return;
    KASSERT(!mm_is_active(mm));
    for (uint32_t i = 0; i < KERNEL_PDE; i++) {
        uint32_t pde = mm->pgdir[i];
        uint32_t *table;

        if (!(pde & PTE_P))
            continue;
        table = phys_to_virt(pde & ~0xFFFu);
        for (int j = 0; j < 1024; j++)
            if (table[j] & PTE_P)
                pmm_free(table[j] & ~0xFFFu);
        pmm_free(pde & ~0xFFFu);
    }
    pmm_free(mm->pgdir_phys);
    vma_free_all(mm->vmas);
    kfree(mm);
}

struct mm *mm_clone(struct mm *src)
{
    struct mm *mm = mm_create();
    struct vma **tail;

    if (mm == NULL)
        return NULL;
    mm->brk_start = src->brk_start;
    mm->brk = src->brk;

    tail = &mm->vmas;
    for (struct vma *v = src->vmas; v != NULL; v = v->next) {
        struct vma *copy = kalloc(sizeof(*copy));
        if (copy == NULL)
            goto fail;
        *copy = *v;
        copy->next = NULL;
        *tail = copy;
        tail = &copy->next;
    }

    for (uint32_t i = 0; i < KERNEL_PDE; i++) {
        uint32_t pde = src->pgdir[i];
        uint32_t *table;

        if (!(pde & PTE_P))
            continue;
        table = phys_to_virt(pde & ~0xFFFu);
        for (uint32_t j = 0; j < 1024; j++) {
            uintptr_t frame;

            if (!(table[j] & PTE_P))
                continue;
            frame = pmm_alloc();
            if (frame == 0)
                goto fail;
            memcpy(phys_to_virt(frame), phys_to_virt(table[j] & ~0xFFFu), PAGE_SIZE);
            if (mm_map(mm, (i << 22) | (j << 12), frame, table[j] & 0xFFF)) {
                pmm_free(frame);
                goto fail;
            }
        }
    }

    return mm;

fail:
    mm_destroy(mm);
    return NULL;
}

void mm_activate(struct mm *mm)
{
    uintptr_t cr3 = mm != NULL ? mm->pgdir_phys : virt_to_phys(kernel_pgdir);

    if (read_cr3() != cr3)
        write_cr3(cr3);
}

struct vma *mm_find_vma(struct mm *mm, uintptr_t addr)
{
    for (struct vma *v = mm->vmas; v != NULL && v->start <= addr; v = v->next)
        if (addr < v->end)
            return v;

    return NULL;
}

static int mm_range_free(struct mm *mm, uintptr_t start, uintptr_t end)
{
    for (struct vma *v = mm->vmas; v != NULL; v = v->next)
        if (v->start < end && start < v->end)
            return 0;

    return 1;
}

static void vma_insert(struct mm *mm, struct vma *vma)
{
    struct vma **link = &mm->vmas;

    while (*link != NULL && (*link)->start < vma->start)
        link = &(*link)->next;
    vma->next = *link;
    *link = vma;
}

int mm_add_vma(struct mm *mm, uintptr_t start, uintptr_t end, uint32_t prot, enum vma_kind kind)
{
    struct vma *vma;

    if (start >= end || start < USER_START || end > USER_END || !mm_range_free(mm, start, end))
        return -ENOMEM;
    vma = kalloc(sizeof(*vma));
    if (vma == NULL)
        return -ENOMEM;
    vma->start = start;
    vma->end = end;
    vma->prot = prot;
    vma->kind = kind;
    vma_insert(mm, vma);

    return 0;
}

/* Maps a zeroed page at va (page aligned) if nothing is mapped there */
static int mm_populate_page(struct mm *mm, uintptr_t va, uint32_t prot)
{
    uint32_t *pte = mm_pte(mm, va, 0);
    uintptr_t frame;

    if (pte != NULL && (*pte & PTE_P))
        return 0;
    frame = pmm_alloc_zero();
    if (frame == 0)
        return -ENOMEM;
    if (mm_map(mm, va, frame, prot_flags(prot))) {
        pmm_free(frame);
        return -ENOMEM;
    }

    return 0;
}

int mm_populate(struct mm *mm, uintptr_t start, uintptr_t end)
{
    for (uintptr_t va = ALIGN_DOWN(start, PAGE_SIZE); va < end; va += PAGE_SIZE) {
        struct vma *v = mm_find_vma(mm, va);

        if (v == NULL)
            return -EFAULT;
        if (mm_populate_page(mm, va, v->prot))
            return -ENOMEM;
    }

    return 0;
}

int mm_write(struct mm *mm, uintptr_t va, const void *src, size_t len)
{
    const uint8_t *in = src;

    while (len > 0) {
        uintptr_t page = ALIGN_DOWN(va, PAGE_SIZE);
        size_t off = va - page;
        size_t chunk = MIN(len, PAGE_SIZE - off);
        uint32_t *pte;

        if (mm_populate(mm, page, page + PAGE_SIZE))
            return -EFAULT;
        pte = mm_pte(mm, page, 0);
        memcpy((uint8_t *) phys_to_virt(*pte & ~0xFFFu) + off, in, chunk);
        in += chunk;
        va += chunk;
        len -= chunk;
    }

    return 0;
}

int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err)
{
    struct vma *v;

    /* Protection violation on a present page */
    if (err & PTE_P)
        return -1;
    v = mm_find_vma(mm, addr);
    if (v == NULL || v->prot == PROT_NONE)
        return -1;
    if ((err & PTE_W) && !(v->prot & PROT_WRITE))
        return -1;

    return mm_populate_page(mm, ALIGN_DOWN(addr, PAGE_SIZE), v->prot) ? -1 : 0;
}

/* Splits v at addr (strictly inside it): v keeps [start, addr), the new region [addr, end) */
static int vma_split(struct vma *v, uintptr_t addr)
{
    struct vma *tail = kalloc(sizeof(*tail));

    if (tail == NULL)
        return -ENOMEM;
    *tail = *v;
    tail->start = addr;
    v->end = addr;
    v->next = tail;

    return 0;
}

static struct vma *mm_heap(struct mm *mm)
{
    for (struct vma *v = mm->vmas; v != NULL; v = v->next)
        if (v->kind == VMA_HEAP)
            return v;

    return NULL;
}

static void vma_remove(struct mm *mm, struct vma *vma)
{
    struct vma **link = &mm->vmas;

    while (*link != vma)
        link = &(*link)->next;
    *link = vma->next;
    kfree(vma);
}

uintptr_t mm_brk(struct mm *mm, uintptr_t addr)
{
    uintptr_t old_end = ALIGN_UP(mm->brk, PAGE_SIZE);
    uintptr_t new_end = ALIGN_UP(addr, PAGE_SIZE);
    struct vma *heap = mm_heap(mm);

    if (addr < mm->brk_start || addr >= USER_MMAP_TOP)
        return mm->brk;

    if (new_end > old_end) {
        if (!mm_range_free(mm, old_end, new_end))
            return mm->brk;
        if (heap == NULL) {
            if (mm_add_vma(mm, mm->brk_start, new_end, PROT_READ | PROT_WRITE, VMA_HEAP))
                return mm->brk;
        } else {
            heap->end = new_end;
        }
    } else if (new_end < old_end && heap != NULL) {
        mm_unmap_range(mm, new_end, old_end);
        if (new_end <= heap->start)
            vma_remove(mm, heap);
        else
            heap->end = new_end;
    }
    mm->brk = addr;

    return addr;
}

int mm_munmap(struct mm *mm, uintptr_t addr, size_t len)
{
    uintptr_t end;
    struct vma *v, *next;

    if ((addr & (PAGE_SIZE - 1)) || len == 0)
        return -EINVAL;
    len = ALIGN_UP(len, PAGE_SIZE);
    end = addr + len;
    if (end < addr || addr < USER_START || end > USER_END)
        return -EINVAL;

    for (v = mm->vmas; v != NULL; v = next) {
        next = v->next;
        if (v->end <= addr || v->start >= end)
            continue;
        if (v->start < addr) {
            if (vma_split(v, addr))
                return -ENOMEM;
            next = v->next;
            continue;
        }
        if (v->end > end) {
            if (vma_split(v, end))
                return -ENOMEM;
            next = v->next;
        }
        vma_remove(mm, v);
    }
    mm_unmap_range(mm, addr, end);

    return 0;
}

/* Highest free gap of len bytes below USER_MMAP_TOP and above the heap */
static uintptr_t mm_find_gap(struct mm *mm, size_t len)
{
    uintptr_t floor = ALIGN_UP(MAX(mm->brk, mm->brk_start), PAGE_SIZE) + 16 * PAGE_SIZE;
    uintptr_t candidate = USER_MMAP_TOP - len;

    if (len > USER_MMAP_TOP)
        return 0;
    while (candidate >= floor) {
        struct vma *hit = NULL;

        for (struct vma *v = mm->vmas; v != NULL; v = v->next)
            if (v->start < candidate + len && candidate < v->end)
                hit = v;
        if (hit == NULL)
            return candidate;
        if (hit->start < len)
            return 0;
        candidate = hit->start - len;
    }

    return 0;
}

long mm_mmap(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags)
{
    int err;

    if (len == 0 || len > USER_END)
        return -EINVAL;
    len = ALIGN_UP(len, PAGE_SIZE);

    if (flags & MAP_FIXED) {
        if ((addr & (PAGE_SIZE - 1)) || addr < USER_START || addr + len > USER_END || addr + len < addr)
            return -EINVAL;
        err = mm_munmap(mm, addr, len);
        if (err)
            return err;
    } else if (addr == 0 || (addr & (PAGE_SIZE - 1)) || addr < USER_START ||
               addr + len > USER_MMAP_TOP || !mm_range_free(mm, addr, addr + len)) {
        addr = mm_find_gap(mm, len);
        if (addr == 0)
            return -ENOMEM;
    }

    err = mm_add_vma(mm, addr, addr + len, prot, VMA_MMAP);
    if (err)
        return err;

    return (long) addr;
}

int mm_mprotect(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot)
{
    uintptr_t end, va;
    struct vma *v;
    int active = mm_is_active(mm);

    if (addr & (PAGE_SIZE - 1))
        return -EINVAL;
    len = ALIGN_UP(len, PAGE_SIZE);
    end = addr + len;
    if (end < addr || addr < USER_START || end > USER_END)
        return -ENOMEM;
    /* The whole range must be mapped */
    for (va = addr; va < end; ) {
        v = mm_find_vma(mm, va);
        if (v == NULL)
            return -ENOMEM;
        va = v->end;
    }
    for (v = mm->vmas; v != NULL; v = v->next) {
        if (v->end <= addr || v->start >= end)
            continue;
        if (v->start < addr) {
            if (vma_split(v, addr))
                return -ENOMEM;
            continue;
        }
        if (v->end > end && vma_split(v, end))
            return -ENOMEM;
        v->prot = prot;
    }
    /* PROT_NONE pages already mapped stay readable */
    for (va = addr; va < end; va += PAGE_SIZE) {
        uint32_t *pte = mm_pte(mm, va, 0);

        if (pte == NULL || !(*pte & PTE_P))
            continue;
        *pte = (*pte & ~PTE_W) | ((prot & PROT_WRITE) ? PTE_W : 0);
        if (active)
            invlpg(va);
    }

    return 0;
}
