#ifndef ARCH_GDT_H
#define ARCH_GDT_H

#include <include/def.h>

/* Loads the kernel GDT (kernel/user code and data, TSS) and the task register */
void gdt_init(void);
/* Loads the task register again, after the BIOS had the CPU */
void gdt_reload_tss(void);
/* Kernel stack the CPU switches to on an interrupt from ring 3 */
void tss_set_kernel_stack(uint32_t esp0);
/* Base of USER_TLS, from the next load of a segment register on */
void gdt_set_tls(uint32_t base);

#endif
