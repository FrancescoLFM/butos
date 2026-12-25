/*
 * Stage 2 (linked at 0x7E00): the real-mode loader has copied the kernel to
 * physical 0x100000. Maps the first 16 MiB both identity (this code) and at
 * 0xC0000000 (the kernel direct map) with 4 MiB pages, enables paging and
 * jumps to the kernel entry at 0xC0100000. The kernel builds its own page
 * directory right away.
 */

#include <stdint.h>

#define PDE_PRESENT     0x001
#define PDE_WRITE       0x002
#define PDE_LARGE       0x080
#define CR4_PSE         0x010
#define CR0_PG          0x80000000
#define KERNEL_BASE     0xC0000000
#define KERNEL_ENTRY    0xC0100000
#define LARGE_PAGE      0x400000
#define MAPPED_PAGES    4

static uint32_t page_directory[1024] __attribute__((aligned(4096)));

void _start(void)
{
    for (int i = 0; i < 1024; i++)
        page_directory[i] = 0;
    for (uint32_t i = 0; i < MAPPED_PAGES; i++) {
        uint32_t pde = (i * LARGE_PAGE) | PDE_PRESENT | PDE_WRITE | PDE_LARGE;

        page_directory[i] = pde;
        page_directory[(KERNEL_BASE / LARGE_PAGE) + i] = pde;
    }

    __asm__ __volatile__ (
        "mov %%cr4, %%eax \n"
        "or %1, %%eax \n"
        "mov %%eax, %%cr4 \n"
        "mov %0, %%cr3 \n"
        "mov %%cr0, %%eax \n"
        "or %2, %%eax \n"
        "mov %%eax, %%cr0 \n"
        "jmp *%3 \n"
        :
        : "r"(page_directory), "i"(CR4_PSE), "i"(CR0_PG), "r"(KERNEL_ENTRY)
        : "eax", "memory");
    for (;;)
        ;
}
