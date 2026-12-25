#ifndef ARCH_GDT_H
#define ARCH_GDT_H

#include <include/def.h>

/* Loads the kernel GDT (kernel/user code and data, TSS) and the task register */
void gdt_init(void);
/* Kernel stack the CPU switches to on an interrupt from ring 3 */
void tss_set_kernel_stack(uint32_t esp0);

#endif
