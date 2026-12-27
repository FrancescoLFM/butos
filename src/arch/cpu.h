#ifndef ARCH_CPU_H
#define ARCH_CPU_H

#include <include/def.h>

/* Segment selectors of the kernel GDT (arch/gdt.c) */
#define KERNEL_CS       0x08
#define KERNEL_DS       0x10
#define USER_CS         0x1B
#define USER_DS         0x23
#define TSS_SEL         0x28
#define USER_TLS        0x33    /* %gs of the threads that asked for one: base chosen by them */

#define EFLAGS_IF       0x00000200
/* Flags user code may change (CF PF AF ZF SF TF DF OF AC) */
#define EFLAGS_USER     0x00040DD5

#define CR0_MP          0x00000002
#define CR0_EM          0x00000004
#define CR0_TS          0x00000008
#define CR0_NE          0x00000020
#define CR0_WP          0x00010000
#define CR0_PG          0x80000000
#define CR4_PSE         0x00000010
#define CR4_PGE         0x00000080
#define CR4_OSFXSR      0x00000200
#define CR4_OSXMMEXCPT  0x00000400

#define DEFINE_CR(n) \
    static force_inline uint32_t read_cr##n(void) \
    { uint32_t v; __asm__ __volatile__ ("mov %%cr" #n ", %0" : "=r"(v)); return v; } \
    static force_inline void write_cr##n(uint32_t v) \
    { __asm__ __volatile__ ("mov %0, %%cr" #n : : "r"(v) : "memory"); }

DEFINE_CR(0)
DEFINE_CR(3)
DEFINE_CR(4)

static force_inline uint32_t read_cr2(void)
{
    uint32_t v;
    __asm__ __volatile__ ("mov %%cr2, %0" : "=r"(v));
    return v;
}

static force_inline void invlpg(uintptr_t addr)
{
    __asm__ __volatile__ ("invlpg (%0)" : : "r"(addr) : "memory");
}

/* Disables interrupts, returns the previous EFLAGS for irq_restore */
static force_inline uint32_t irq_save(void)
{
    uint32_t flags;
    __asm__ __volatile__ ("pushfl \n popl %0 \n cli" : "=r"(flags) : : "memory");
    return flags;
}

static force_inline void irq_restore(uint32_t flags)
{
    if (flags & EFLAGS_IF)
        __asm__ __volatile__ ("sti" : : : "memory");
}

static force_inline void irq_enable(void) { __asm__ __volatile__ ("sti" : : : "memory"); }
static force_inline void irq_disable(void) { __asm__ __volatile__ ("cli" : : : "memory"); }

static force_inline uint32_t read_ebp(void)
{
    uint32_t v;
    __asm__ __volatile__ ("mov %%ebp, %0" : "=r"(v));
    return v;
}

#endif
