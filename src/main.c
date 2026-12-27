#include <include/asm.h>
#include <include/version.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <arch/pit.h>
#include <arch/fpu.h>
#include <arch/panic.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/kheap.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <net/net.h>
#include <fs/vfs.h>
#include <drivers/console.h>
#include <drivers/keyboard.h>
#include <drivers/serial.h>
#include <drivers/rtc.h>
#include <drivers/usb/usb.h>
#include <drivers/video/fb.h>
#include <libs/print.h>
#include <libs/random.h>

#define INIT_PATH   "/sbin/init"

extern char __kernel_end[];

/* Called by entry.s on the boot stack, which becomes the idle process */
void kmain(void)
{
    uint32_t mem;
    int err;

    gdt_init();
    idt_init();
    serial_init();
    console_init();

    mem = cmos_memory_size();
    vmm_init(mem);
    pmm_init(mem, KERNEL_PHYS_LOAD, virt_to_phys(__kernel_end));
    kheap_init();
    fpu_init();
    video_init();
    proc_init();

    printk("%s %s %s (%s), %u MiB of RAM, %u MiB usable\n", BUTOS_SYSNAME, BUTOS_RELEASE,
           BUTOS_VERSION, BUTOS_MACHINE, mem >> 20, (unsigned) (pmm_total_frames() >> 8));

    pit_init();
    time_init(rtc_read_time());
    random_init();
    keyboard_start();
    serial_enable_input();
    net_init();
    usb_init();
    irq_enable();

    err = vfs_init();
    if (err)
        panic("can't mount the root filesystem (error %d)", -err);
    proc_start_init(INIT_PATH);
    sched_idle();
}
