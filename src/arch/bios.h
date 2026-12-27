#ifndef ARCH_BIOS_H
#define ARCH_BIOS_H

#include <include/def.h>

/*
 * Calls to the BIOS from the kernel: the CPU goes back to real mode for the
 * time of one software interrupt. Interrupts are disabled and masked at the
 * PIC meanwhile (their vectors aren't the ones the BIOS expects), so a call
 * may cost some clock ticks: only for rare things like changing video mode.
 *
 * The BIOS only reaches the first MiB, which the frame allocator never gives
 * away: data goes through bios_buffer().
 */

struct bios_regs {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp;
    uint16_t ds, es;
    uint32_t eflags;            /* returned */
} __packed;

#define BIOS_BUFFER_SIZE    4096

/* int vector with the registers of r, which gets those returned. After vmm_init and gdt_init */
void bios_int(uint8_t vector, struct bios_regs *r);
/* Memory both sides can reach, at bios_buffer_segment():0 for the BIOS */
void *bios_buffer(void);
uint16_t bios_buffer_segment(void);
/* What a real mode far pointer refers to */
void *bios_far_ptr(uint16_t segment, uint16_t offset);

#endif
