#include <arch/bios.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/pic.h>
#include <include/asm.h>
#include <mm/vmm.h>
#include <libs/string.h>

/* Physical addresses, free since the loader finished (arch/realmode.s has the same ones) */
#define BIOS_STUB       0x8000u     /* the stack of the BIOS is below */
#define BIOS_BUFFER     0x9000u

/* arch/realmode.s */
extern const uint8_t bios_stub[], bios_stub_end[], bios_stub_regs[], bios_stub_vector[];
extern void bios_enter(void);

void bios_int(uint8_t vector, struct bios_regs *r)
{
    uint8_t *stub = phys_to_virt(BIOS_STUB);
    struct bios_regs *regs = (struct bios_regs *) (stub + (bios_stub_regs - bios_stub));
    uint32_t flags = irq_save(), cr3 = read_cr3();
    uint8_t mask1 = inb(PIC1 + DATA), mask2 = inb(PIC2 + DATA);

    /* The BIOS may enable interrupts */
    outb(PIC1 + DATA, 0xFF);
    outb(PIC2 + DATA, 0xFF);

    memcpy(stub, bios_stub, (size_t) (bios_stub_end - bios_stub));
    stub[bios_stub_vector - bios_stub] = vector;
    *regs = *r;

    vmm_map_low(1);
    write_cr3(vmm_kernel_pgdir());
    bios_enter();
    vmm_map_low(0);
    write_cr3(cr3);
    gdt_reload_tss();

    *r = *regs;
    outb(PIC1 + DATA, mask1);
    outb(PIC2 + DATA, mask2);
    irq_restore(flags);
}

void *bios_buffer(void)
{
    return phys_to_virt(BIOS_BUFFER);
}

uint16_t bios_buffer_segment(void)
{
    return BIOS_BUFFER >> 4;
}

void *bios_far_ptr(uint16_t segment, uint16_t offset)
{
    return phys_to_virt(((uint32_t) segment << 4) + offset);
}
