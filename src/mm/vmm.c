#include <mm/vmm.h>
#include <mm/pmm.h>
#include <mm/kheap.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <fs/vfs.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/mman.h>
#include <butos/signal.h>

#define PDE_INDEX(va)   ((va) >> 22)
#define PTE_INDEX(va)   (((va) >> 12) & 0x3FF)
#define KERNEL_PDE      PDE_INDEX(KERNEL_BASE)
#define LARGE_PAGE      0x400000u

#define MSR_PAT         0x277
#define CPUID_PAT       (1u << 16)
/* The memory types at reset, but entry 1 (PTE_PWT alone) is write-combining */
#define PAT_LOW         0x00070106u
#define PAT_HIGH        0x00070406u

static uint32_t kernel_pgdir[1024] __aligned(PAGE_SIZE);

/* Without a PAT, PTE_WC means write-through: slower but still right for a frame buffer */
static void pat_init(void)
{
    uint32_t eax = 1, ebx, ecx, edx;

    __asm__ __volatile__ ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (edx & CPUID_PAT)
        __asm__ __volatile__ ("wbinvd \n wrmsr" : : "c"(MSR_PAT), "a"(PAT_LOW), "d"(PAT_HIGH) : "memory");
}

void vmm_init(uint32_t mem_bytes)
{
    uint32_t pages;

    if (mem_bytes > DIRECT_MAP_SIZE)
        mem_bytes = DIRECT_MAP_SIZE;
    pages = ALIGN_UP(mem_bytes, LARGE_PAGE) / LARGE_PAGE;

    memset(kernel_pgdir, 0, sizeof(kernel_pgdir));
    for (uint32_t i = 0; i < pages; i++)
        kernel_pgdir[KERNEL_PDE + i] = (i * LARGE_PAGE) | PTE_P | PTE_W | PTE_PS | PTE_G;

    pat_init();
    write_cr4(read_cr4() | CR4_PSE | CR4_PGE);
    write_cr3(virt_to_phys(kernel_pgdir));
    /* The kernel must fault when writing to read-only user pages (copy_to_user) */
    write_cr0(read_cr0() | CR0_WP);
}

uintptr_t vmm_kernel_pgdir(void)
{
    return virt_to_phys(kernel_pgdir);
}

static volatile void *map_device(uintptr_t phys, size_t size, uint32_t type)
{
    static uintptr_t next = MMIO_BASE;
    uintptr_t base = ALIGN_DOWN(phys, LARGE_PAGE), va = next;
    size_t pages = (phys - base + size + LARGE_PAGE - 1) / LARGE_PAGE;

    if (pages > (MMIO_END - next) / LARGE_PAGE)
        return NULL;
    for (size_t i = 0; i < pages; i++) {
        kernel_pgdir[PDE_INDEX(next)] = (base + i * LARGE_PAGE) | PTE_P | PTE_W | PTE_PS | PTE_G | type;
        invlpg(next);
        next += LARGE_PAGE;
    }

    return (volatile void *) (va + (phys - base));
}

volatile void *vmm_map_mmio(uintptr_t phys, size_t size)
{
    return map_device(phys, size, PTE_PWT | PTE_PCD);
}

volatile void *vmm_map_wc(uintptr_t phys, size_t size)
{
    return map_device(phys, size, PTE_WC);
}

void vmm_map_low(int on)
{
    /* Address spaces never have anything there: only this page directory changes */
    kernel_pgdir[0] = on ? PTE_P | PTE_W | PTE_PS : 0;
    invlpg(0);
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
    return PTE_P | (prot != PROT_NONE ? PTE_U : 0) | ((prot & PROT_WRITE) ? PTE_W : 0);
}

static int mm_map(struct mm *mm, uintptr_t va, uintptr_t frame, uint32_t flags)
{
    uint32_t *pte = mm_pte(mm, va, 1);

    if (pte == NULL)
        return -ENOMEM;
    *pte = frame | flags;
    if (!(flags & PTE_DEVICE))
        mm->resident++;
    if (mm_is_active(mm))
        invlpg(va);

    return 0;
}

static uint32_t vma_page(const struct vma *v, uintptr_t va)
{
    return v->pgoff + (va - v->start) / PAGE_SIZE;
}

void mm_unmap(struct vma *v, uintptr_t start, uintptr_t end)
{
    struct mm *mm = v->mm;
    int active = mm_is_active(mm);

    for (uintptr_t va = start; va < end; va += PAGE_SIZE) {
        uint32_t *pte = mm_pte(mm, va, 0);

        if (pte == NULL) {
            /* Skip the rest of a missing page table */
            va = ALIGN_DOWN(va, LARGE_PAGE) + LARGE_PAGE - PAGE_SIZE;
            continue;
        }
        if ((*pte & PTE_P) && !(*pte & PTE_DEVICE)) {
            if ((*pte & PTE_SHARED) && (*pte & PTE_D))
                vmobj_mark_dirty(v->obj, vma_page(v, va));
            pmm_free(*pte & ~0xFFFu);
            mm->resident--;
        }
        *pte = 0;
        if (active)
            invlpg(va);
    }
}

void mm_collect_dirty(struct vma *v)
{
    int active = mm_is_active(v->mm);

    for (uintptr_t va = v->start; va < v->end; va += PAGE_SIZE) {
        uint32_t *pte = mm_pte(v->mm, va, 0);

        if (pte == NULL) {
            va = ALIGN_DOWN(va, LARGE_PAGE) + LARGE_PAGE - PAGE_SIZE;
            continue;
        }
        if ((*pte & (PTE_P | PTE_D)) != (PTE_P | PTE_D))
            continue;
        vmobj_mark_dirty(v->obj, vma_page(v, va));
        *pte &= ~PTE_D;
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

void mm_destroy(struct mm *mm)
{
    if (mm == NULL)
        return;
    KASSERT(!mm_is_active(mm));
    while (mm->vmas != NULL) {
        struct vma *v = mm->vmas;

        if (v->obj != NULL) {
            /* May write the file back, for which the pages must be accounted for */
            mm_unmap(v, v->start, v->end);
            vmobj_detach(v);
        }
        mm->vmas = v->next;
        kfree(v);
    }
    for (uint32_t i = 0; i < KERNEL_PDE; i++) {
        uint32_t pde = mm->pgdir[i];
        uint32_t *table;

        if (!(pde & PTE_P))
            continue;
        table = phys_to_virt(pde & ~0xFFFu);
        for (int j = 0; j < 1024; j++)
            if ((table[j] & PTE_P) && !(table[j] & PTE_DEVICE))
                pmm_free(table[j] & ~0xFFFu);
        pmm_free(pde & ~0xFFFu);
    }
    pmm_free(mm->pgdir_phys);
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
        copy->mm = mm;
        if (v->obj != NULL)
            vmobj_attach(v->obj, copy);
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
            if (!(table[j] & PTE_P))
                continue;
            if (!(table[j] & (PTE_DEVICE | PTE_SHARED)))
                table[j] &= ~PTE_W;
            /* A shared page is dirty only once */
            if (mm_map(mm, (i << 22) | (j << 12), table[j] & ~0xFFFu, table[j] & 0xFFF & ~PTE_D))
                goto fail;
            if (!(table[j] & PTE_DEVICE))
                pmm_ref(table[j] & ~0xFFFu);
        }
    }
    /* The parent can't write to its own pages anymore */
    if (mm_is_active(src))
        write_cr3(src->pgdir_phys);

    return mm;

fail:
    if (mm_is_active(src))
        write_cr3(src->pgdir_phys);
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
    vma = kcalloc(1, sizeof(*vma));
    if (vma == NULL)
        return -ENOMEM;
    vma->mm = mm;
    vma->start = start;
    vma->end = end;
    vma->prot = prot;
    vma->kind = kind;
    vma->maxprot = PROT_READ | PROT_WRITE | PROT_EXEC;
    vma_insert(mm, vma);

    return 0;
}

/* Private copy of a frame, 0 when out of memory */
static uintptr_t copy_frame(uintptr_t frame)
{
    uintptr_t copy = pmm_alloc();

    if (copy)
        memcpy(phys_to_virt(copy), phys_to_virt(frame), PAGE_SIZE);

    return copy;
}

/* Maps the page of v at va (page aligned) if nothing is mapped there: a zeroed one, that of the
   device or of the object (of which a private region gets its copy at once if write is set) */
static int mm_populate_page(struct mm *mm, uintptr_t va, struct vma *v, int write)
{
    uint32_t *pte = mm_pte(mm, va, 0), flags = prot_flags(v->prot);
    uintptr_t frame;
    int err;

    if (pte != NULL && (*pte & PTE_P))
        return 0;
    if (v->kind == VMA_DEVICE)
        /* It may also be RAM that belongs to a driver: with the caches, as in the kernel */
        return mm_map(mm, va, v->phys + (va - v->start), flags | PTE_DEVICE |
                      (v->phys < pmm_total_frames() * PAGE_SIZE ? 0 : PTE_WC));
    if (v->obj != NULL) {
        err = vmobj_page(v->obj, vma_page(v, va), &frame);
        if (err)
            return err;
        if (v->shared || !write) {
            pmm_ref(frame);
            flags = v->shared ? flags | PTE_SHARED : flags & ~PTE_W;
        } else {
            frame = copy_frame(frame);
        }
    } else {
        frame = pmm_alloc_zero();
    }
    if (frame == 0)
        return -ENOMEM;
    if (mm_map(mm, va, frame, flags)) {
        pmm_free(frame);
        return -ENOMEM;
    }

    return 0;
}

/* Puts a copy in the place of a page that others have too */
static int mm_own_page(struct mm *mm, uintptr_t va, uint32_t *pte)
{
    uintptr_t frame = *pte & ~0xFFFu, copy;

    if ((*pte & (PTE_SHARED | PTE_DEVICE | PTE_W)) || pmm_refs(frame) <= 1)
        return 0;
    copy = copy_frame(frame);
    if (copy == 0)
        return -ENOMEM;
    *pte = copy | (*pte & 0xFFF);
    pmm_free(frame);
    if (mm_is_active(mm))
        invlpg(va);

    return 0;
}

/* First write to a page mapped read-only in a writable region */
static int mm_make_writable(struct mm *mm, uintptr_t va, uint32_t *pte)
{
    int err = mm_own_page(mm, va, pte);

    if (err)
        return err;
    *pte |= PTE_W;
    if (mm_is_active(mm))
        invlpg(va);

    return 0;
}

int mm_populate(struct mm *mm, uintptr_t start, uintptr_t end)
{
    for (uintptr_t va = ALIGN_DOWN(start, PAGE_SIZE); va < end; va += PAGE_SIZE) {
        struct vma *v = mm_find_vma(mm, va);

        if (v == NULL)
            return -EFAULT;
        if (mm_populate_page(mm, va, v, 0))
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
        if (mm_own_page(mm, page, pte))
            return -ENOMEM;
        memcpy((uint8_t *) phys_to_virt(*pte & ~0xFFFu) + off, in, chunk);
        in += chunk;
        va += chunk;
        len -= chunk;
    }

    return 0;
}

int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err)
{
    struct vma *v = mm_find_vma(mm, addr);
    int write = (err & PTE_W) != 0, r;
    uint32_t *pte;

    if (v == NULL || v->prot == PROT_NONE || (write && !(v->prot & PROT_WRITE)))
        return SIGSEGV;
    addr = ALIGN_DOWN(addr, PAGE_SIZE);
    if (!(err & PTE_P)) {
        r = mm_populate_page(mm, addr, v, write);
    } else {
        pte = mm_pte(mm, addr, 0);
        if (!write || pte == NULL || !(*pte & PTE_P))
            return SIGSEGV;
        r = mm_make_writable(mm, addr, pte);
    }

    return r == 0 ? 0 : r == -ENOMEM ? SIGSEGV : SIGBUS;
}

/* Splits v at addr (strictly inside it): v keeps [start, addr), the new region [addr, end) */
static int vma_split(struct vma *v, uintptr_t addr)
{
    struct vma *tail = kalloc(sizeof(*tail));

    if (tail == NULL)
        return -ENOMEM;
    *tail = *v;
    tail->start = addr;
    tail->phys += addr - v->start;      /* only means something for a device */
    tail->pgoff = vma_page(v, addr);    /* and this for an object */
    if (v->obj != NULL)
        vmobj_attach(v->obj, tail);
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
    vmobj_detach(vma);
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
        mm_unmap(heap, new_end, old_end);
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
        mm_unmap(v, v->start, v->end);
        vma_remove(mm, v);
    }

    return 0;
}

uintptr_t mm_find_gap(struct mm *mm, size_t len)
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

/* Address for a new mapping of len bytes (page aligned), free, or -errno */
static long mm_place(struct mm *mm, uintptr_t addr, size_t len, uint32_t flags)
{
    int err;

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

    return (long) addr;
}

long mm_mmap(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags)
{
    long base;
    int err;

    if (len == 0 || len > USER_END)
        return -EINVAL;
    len = ALIGN_UP(len, PAGE_SIZE);
    base = mm_place(mm, addr, len, flags);
    if (IS_ERR_VALUE(base))
        return base;
    err = mm_add_vma(mm, (uintptr_t) base, (uintptr_t) base + len, prot, VMA_MMAP);

    return err ? err : base;
}

long mm_mmap_device(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags,
                    uintptr_t phys, uint32_t maxprot)
{
    long base = mm_mmap(mm, addr, len, prot, flags);
    struct vma *v;

    if (IS_ERR_VALUE(base))
        return base;
    v = mm_find_vma(mm, (uintptr_t) base);
    v->kind = VMA_DEVICE;
    v->phys = phys;
    v->maxprot = maxprot;
    /* All at once, there is nothing to allocate but the page tables; faults do what is left */
    if (prot != PROT_NONE)
        mm_populate(mm, v->start, v->end);

    return base;
}

long mm_mmap_object(struct mm *mm, uintptr_t addr, size_t len, uint32_t prot, uint32_t flags,
                    struct vnode *vp, uint32_t pgoff, uint32_t maxprot)
{
    long base = mm_mmap(mm, addr, len, prot, flags);
    struct vmobj *obj;
    struct vma *v;

    if (IS_ERR_VALUE(base))
        return base;
    obj = vmobj_get(vp);
    if (obj == NULL) {
        mm_munmap(mm, (uintptr_t) base, len);
        return -ENOMEM;
    }
    v = mm_find_vma(mm, (uintptr_t) base);
    v->shared = (flags & MAP_SHARED) != 0;
    v->pgoff = pgoff;
    v->maxprot = maxprot;
    vmobj_attach(obj, v);

    return base;
}

int mm_map_image(struct mm *mm, uintptr_t start, uintptr_t end, uint32_t prot, struct vnode *vp, uint32_t pgoff)
{
    struct vmobj *obj;
    struct vma *v;
    int err = mm_add_vma(mm, start, end, prot, VMA_IMAGE);

    if (err)
        return err;
    obj = vmobj_get(vp);
    if (obj == NULL) {
        mm_munmap(mm, start, end - start);
        return -ENOMEM;
    }
    v = mm_find_vma(mm, start);
    v->pgoff = pgoff;
    v->text = 1;
    vmobj_attach(obj, v);

    return 0;
}

int mm_msync(struct mm *mm, uintptr_t addr, size_t len)
{
    uintptr_t end = addr + ALIGN_UP(len, PAGE_SIZE);
    int r;

    if (addr & (PAGE_SIZE - 1))
        return -EINVAL;
    if (end < addr)
        return -ENOMEM;
    while (addr < end) {
        struct vma *v = mm_find_vma(mm, addr);

        if (v == NULL)
            return -ENOMEM;
        if (v->shared && v->obj != NULL && v->obj->vnode != NULL) {
            struct mount *m = v->obj->vnode->mnt;

            r = vmobj_flush(v->obj->vnode);
            if (r > 0 && m->ops != NULL && m->ops->sync != NULL)
                r = m->ops->sync(m);
            if (r < 0)
                return r;
        }
        addr = v->end;
    }

    return 0;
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
        if (prot & ~v->maxprot)
            return -EACCES;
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
    for (va = addr; va < end; va += PAGE_SIZE) {
        uint32_t *pte = mm_pte(mm, va, 0);

        if (pte == NULL || !(*pte & PTE_P))
            continue;
        /* Writing is up to the next fault, which knows whether the page has to be copied */
        *pte = (*pte & ~(PTE_W | PTE_U)) | (prot_flags(prot) & ~PTE_W);
        if (active)
            invlpg(va);
    }

    return 0;
}
