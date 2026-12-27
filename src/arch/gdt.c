#include <arch/gdt.h>
#include <arch/cpu.h>
#include <libs/string.h>

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  gran;
    uint8_t  base_high;
} __packed;

struct gdt_ptr {
    uint16_t limit;
    uint32_t base;
} __packed;

struct tss {
    uint32_t prev, esp0, ss0, esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs, ldt;
    uint16_t trap, iomap_base;
} __packed;

static struct gdt_entry gdt[7];
static struct tss tss;

static void gdt_set(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran)
{
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].base_low  = base & 0xFFFF;
    gdt[i].base_mid  = (base >> 16) & 0xFF;
    gdt[i].access    = access;
    gdt[i].gran      = (uint8_t) (((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].base_high = (base >> 24) & 0xFF;
}

/* The segment covers 4 GiB from its base on, around the end of the addresses too: variables
   are at negative offsets. What can be reached is up to the page tables */
void gdt_set_tls(uint32_t base)
{
    gdt_set(6, base, 0xFFFFF, 0xF2, 0xC0);
}

void gdt_init(void)
{
    struct gdt_ptr ptr;

    gdt_set(0, 0, 0, 0, 0);
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xC0);     /* 0x08 kernel code */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xC0);     /* 0x10 kernel data */
    gdt_set(3, 0, 0xFFFFF, 0xFA, 0xC0);     /* 0x18 user code (DPL 3) */
    gdt_set(4, 0, 0xFFFFF, 0xF2, 0xC0);     /* 0x20 user data (DPL 3) */

    memset(&tss, 0, sizeof(tss));
    tss.ss0 = KERNEL_DS;
    /* No I/O permission bitmap: user port accesses fault */
    tss.iomap_base = sizeof(tss);
    gdt_set(5, (uint32_t) &tss, sizeof(tss) - 1, 0x89, 0x00);  /* 0x28 TSS */

    gdt_set_tls(0);                                             /* 0x30 thread local storage */

    ptr.limit = sizeof(gdt) - 1;
    ptr.base = (uint32_t) gdt;
    __asm__ __volatile__ (
        "lgdt (%0) \n"
        "mov %1, %%ax \n"
        "mov %%ax, %%ds \n"
        "mov %%ax, %%es \n"
        "mov %%ax, %%fs \n"
        "mov %%ax, %%gs \n"
        "mov %%ax, %%ss \n"
        "ljmp %2, $1f \n"
        "1: \n"
        "mov %3, %%ax \n"
        "ltr %%ax \n"
        :
        : "r"(&ptr), "i"(KERNEL_DS), "i"(KERNEL_CS), "i"(TSS_SEL)
        : "eax", "memory");
}

void gdt_reload_tss(void)
{
    gdt[5].access = 0x89;       /* ltr wants a TSS that isn't marked as busy */
    __asm__ __volatile__ ("ltr %%ax" : : "a"(TSS_SEL) : "memory");
}

void tss_set_kernel_stack(uint32_t esp0)
{
    tss.esp0 = esp0;
}
