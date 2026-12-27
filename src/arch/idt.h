#ifndef ARCH_IDT_H
#define ARCH_IDT_H

#include <include/def.h>

#define ISR_NUM         32
#define IRQ_NUM         16
#define IRQ(num)        ((ISR_NUM) + (num))
#define IDT_ENTRIES     256
#define SYSCALL_VECTOR  0x80

/*
 * Registers saved by arch/isr.s on every interrupt, exception and system
 * call, lowest address first. useresp/ss are only valid when the CPU came
 * from ring 3 ((cs & 3) == 3).
 */
struct trapframe {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp_kernel, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
    uint32_t useresp, ss;
};

#define TF_FROM_USER(tf)    (((tf)->cs & 3) == 3)

typedef void (*irq_handler_t)(struct trapframe *);

/* Fills the IDT (exceptions, remapped IRQs, int 0x80 with DPL 3) and loads it */
void idt_init(void);
/* Installs the handler of an IRQ line (0-15) */
/* PCI devices share their lines: every handler of one is called, up to this many */
#define IRQ_SHARED_MAX  6
void irq_set_handler(int irq, irq_handler_t handler);
void irq_unmask(int irq);

/* Restores a trapframe and irets (arch/isr.s); the stack must point to the frame */
extern void trap_return(void);

#endif
