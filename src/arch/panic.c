#include <arch/panic.h>
#include <arch/cpu.h>
#include <include/asm.h>
#include <drivers/console.h>
#include <libs/print.h>
#include <proc/proc.h>
#include <stdarg.h>

extern char __kernel_start[], __text_end[];

static int panicking = 0;

static void backtrace(uint32_t ebp)
{
    uint32_t *frame;

    printk_c(RED, "Backtrace:\n");
    for (int depth = 0; depth < 16 && ebp >= (uint32_t) __kernel_start && (ebp & 3) == 0; depth++) {
        frame = (uint32_t *) ebp;
        /* Only return addresses inside the kernel text, the chain ends at a user frame */
        if (frame[1] < (uint32_t) __kernel_start || frame[1] >= (uint32_t) __text_end)
            break;
        printk_c(RED, "  [%d] 0x%08x\n", depth, frame[1]);
        if (frame[0] <= ebp)
            break;
        ebp = frame[0];
    }
}

static __noreturn void panic_halt(void)
{
    /* isa-debug-exit (make test): QEMU exits with status (0x7f << 1) | 1 */
    outl(0xf4, 0x7f);
    for (;;)
        __asm__ __volatile__ ("cli \n hlt");
}

static void panic_header(void)
{
    irq_disable();
    if (panicking++)
        panic_halt();
    console_set_graphics(0);
    printk_c(RED, "\nKERNEL PANIC");
    if (current != NULL)
        printk_c(RED, " (pid %d, %s)", current->pid, current->name);
    printk_c(RED, ": ");
}

void panic(const char *fmt, ...)
{
    va_list list;

    panic_header();
    va_start(list, fmt);
    vprintk_c(RED, (char *) fmt, list);
    va_end(list);
    putc_c(RED, '\n');
    backtrace(read_ebp());
    panic_halt();
}

void panic_trap(struct trapframe *tf, const char *what)
{
    panic_header();
    printk_c(RED, "%s (vector %u, error 0x%x)\n", what, tf->int_no, tf->err_code);
    printk_c(RED, "EIP %08x  CS %04x  EFLAGS %08x  CR2 %08x  CR3 %08x\n",
             tf->eip, tf->cs, tf->eflags, read_cr2(), read_cr3());
    printk_c(RED, "EAX %08x  EBX %08x  ECX %08x  EDX %08x\n", tf->eax, tf->ebx, tf->ecx, tf->edx);
    printk_c(RED, "ESI %08x  EDI %08x  EBP %08x  ESP %08x\n",
             tf->esi, tf->edi, tf->ebp, tf->esp_kernel + 20);
    printk_c(RED, "  [-] 0x%08x\n", tf->eip);
    backtrace(tf->ebp);
    panic_halt();
}
