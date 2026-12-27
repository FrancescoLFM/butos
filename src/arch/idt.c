#include <arch/idt.h>
#include <arch/pic.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <arch/uaccess.h>
#include <include/asm.h>
#include <libs/random.h>
#include <mm/vmm.h>
#include <proc/proc.h>
#include <proc/signal.h>
#include <sys/syscall.h>
#include <butos/signal.h>

extern const uint32_t isr_table[48];
extern void isr128(void);

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  type_attr;
    uint16_t offset_high;
} __packed;

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __packed;

static struct idt_entry idt[IDT_ENTRIES];
static irq_handler_t irq_handlers[IRQ_NUM][IRQ_SHARED_MAX];

/* 32-bit interrupt gate (interrupts disabled on entry), dpl 0 or 3 */
static void idt_set_gate(int n, uint32_t handler, int dpl)
{
    idt[n].offset_low  = handler & 0xFFFF;
    idt[n].offset_high = (handler >> 16) & 0xFFFF;
    idt[n].selector    = KERNEL_CS;
    idt[n].zero        = 0;
    idt[n].type_attr   = (uint8_t) (0x8E | (dpl << 5));
}

void idt_init(void)
{
    struct idt_ptr ptr;

    for (int i = 0; i < 48; i++)
        idt_set_gate(i, isr_table[i], 0);
    /* int3 and into may be used directly by user code */
    idt_set_gate(3, isr_table[3], 3);
    idt_set_gate(4, isr_table[4], 3);
    idt_set_gate(SYSCALL_VECTOR, (uint32_t) isr128, 3);

    /* Every line masked until a driver installs its handler (the cascade stays open) */
    remap_pic(IRQ(0), IRQ(8), 0xFFFF & ~BIT(2));

    ptr.limit = sizeof(idt) - 1;
    ptr.base = (uint32_t) idt;
    __asm__ __volatile__ ("lidt (%0)" : : "r"(&ptr) : "memory");
}

void irq_set_handler(int irq, irq_handler_t handler)
{
    irq_handler_t *h = irq_handlers[irq];
    int i;

    for (i = 0; i < IRQ_SHARED_MAX && h[i] != NULL && h[i] != handler; i++)
        ;
    if (i == IRQ_SHARED_MAX)
        panic("too many drivers on IRQ %d", irq);
    h[i] = handler;
    irq_unmask(irq);
    if (irq >= 8)
        irq_unmask(2);      /* the cascade */
}

void irq_unmask(int irq)
{
    uint16_t port = irq < 8 ? (PIC1 | DATA) : (PIC2 | DATA);
    uint8_t mask = inb(port);

    outb(port, mask & ~BIT(irq & 7));
}

static const char *exception_names[] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range exceeded",
    "Invalid opcode", "Device not available", "Double fault", "Coprocessor segment overrun",
    "Invalid TSS", "Segment not present", "Stack fault", "General protection fault",
    "Page fault", "Reserved", "x87 floating point error", "Alignment check",
    "Machine check", "SIMD floating point error",
};

const char *exception_name(uint32_t n)
{
    return n < ARR_SIZE(exception_names) ? exception_names[n] : "Reserved";
}

/* Signal a user-mode exception turns into */
static int exception_signal(uint32_t n)
{
    switch (n) {
    case 0: case 7: case 16: case 19:
        return SIGFPE;
    case 1: case 3:
        return SIGTRAP;
    case 6:
        return SIGILL;
    case 10: case 11: case 12: case 17:
        return SIGBUS;
    default:
        return SIGSEGV;
    }
}

static void exception_handler(struct trapframe *tf)
{
    uint32_t addr = 0;
    int sig = exception_signal(tf->int_no);

    if (tf->int_no == 14) {
        addr = read_cr2();
        /* Demand paging and copy on write (also on kernel copies to user memory). It may
           have to read from the disk */
        if (addr < USER_END && current != NULL && current->mm != NULL) {
            irq_restore(tf->eflags);
            sig = vmm_handle_fault(current->mm, addr, tf->err_code);
            irq_disable();
            if (sig == 0)
                return;
        }
    }

    if (TF_FROM_USER(tf)) {
        siginfo_t info = { .si_code = SI_KERNEL, .si_addr = (void *) tf->eip };

        if (tf->int_no == 14) {
            /* Bit 0 of the error code: the page was there */
            info.si_code = sig == SIGBUS ? BUS_ADRERR : (tf->err_code & 1) ? SEGV_ACCERR : SEGV_MAPERR;
            info.si_addr = (void *) addr;
        }
        signal_force_info(sig, &info);
        return;
    }

    /* A copy_{to,from}_user hit an invalid user address: it returns -EFAULT */
    if (tf->int_no == 14 && addr < USER_END && uaccess_fixup(tf))
        return;

    panic_trap(tf, exception_name(tf->int_no));
}

/* An IRQ 7 or 15 without the in-service bit set is spurious and must not be acknowledged */
static int irq_spurious(int irq)
{
    uint16_t pic = irq == 7 ? PIC1 : PIC2;

    if (irq != 7 && irq != 15)
        return 0;
    outb(pic | COMMAND, 0x0B);
    if (inb(pic | COMMAND) & 0x80)
        return 0;
    if (irq == 15)
        end_of_interrupt(PIC1);

    return 1;
}

static void irq_dispatch(struct trapframe *tf)
{
    int irq = (int) tf->int_no - ISR_NUM;

    if (irq_spurious(irq))
        return;
    if (irq >= 8)
        end_of_interrupt(PIC2);
    end_of_interrupt(PIC1);
    random_event((uint32_t) irq);
    for (int i = 0; i < IRQ_SHARED_MAX && irq_handlers[irq][i] != NULL; i++)
        irq_handlers[irq][i](tf);
}

void trap_dispatch(struct trapframe *tf)
{
    int user = TF_FROM_USER(tf);

    if (user && current != NULL)
        current_thread->tf = tf;

    if (tf->int_no < ISR_NUM)
        exception_handler(tf);
    else if (tf->int_no < ISR_NUM + IRQ_NUM)
        irq_dispatch(tf);
    else if (tf->int_no == SYSCALL_VECTOR)
        syscall_dispatch(tf);

    /* Rescheduling and signal delivery only happen on the way back to user mode */
    if (user)
        return_to_user(tf);
}
