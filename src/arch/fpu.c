#include <arch/fpu.h>
#include <arch/cpu.h>
#include <libs/string.h>

static uint8_t fpu_initial[FPU_STATE_SIZE] __aligned(16);
static uint32_t mxcsr_mask = 0x0000FFBF;

void fpu_init(void)
{
    uint32_t mask;

    write_cr0((read_cr0() | CR0_MP | CR0_NE) & ~(CR0_EM | CR0_TS));
    write_cr4(read_cr4() | CR4_OSFXSR | CR4_OSXMMEXCPT);
    __asm__ __volatile__ ("fninit");
    /* Default MXCSR: every SSE exception masked */
    mask = 0x1F80;
    __asm__ __volatile__ ("ldmxcsr %0" : : "m"(mask));
    fpu_save(fpu_initial);
    /* Bytes 28-31 of the area: the MXCSR bits the CPU supports (0 means the default) */
    memcpy(&mask, fpu_initial + 28, sizeof(mask));
    if (mask != 0)
        mxcsr_mask = mask;
}

void fpu_save(void *area)
{
    __asm__ __volatile__ ("fxsave (%0)" : : "r"(area) : "memory");
}

void fpu_restore(void *area)
{
    __asm__ __volatile__ ("fxrstor (%0)" : : "r"(area) : "memory");
}

void fpu_init_state(void *area)
{
    memcpy(area, fpu_initial, FPU_STATE_SIZE);
}

void fpu_sanitize(void *area)
{
    uint32_t mxcsr;

    memcpy(&mxcsr, (uint8_t *) area + 24, sizeof(mxcsr));
    mxcsr &= mxcsr_mask;
    memcpy((uint8_t *) area + 24, &mxcsr, sizeof(mxcsr));
}
