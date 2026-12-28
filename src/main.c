#include <include/asm.h>
#include <include/version.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <arch/pit.h>
#include <arch/fpu.h>
#include <arch/panic.h>
#include <mm/memmap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/kheap.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <net/net.h>
#include <fs/blk.h>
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
#define ROOT_WAIT   30      /* seconds */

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

    mem = memmap_init();
    vmm_init(mem);
    pmm_init(mem, KERNEL_PHYS_LOAD, virt_to_phys(__kernel_end));
    kheap_init();
    fpu_init();
    video_init();
    proc_init();

    printk("%s %s %s (%s), %u MiB of RAM, %u MiB usable\n", BUTOS_SYSNAME, BUTOS_RELEASE,
           BUTOS_VERSION, BUTOS_MACHINE, (unsigned) memmap_total(), (unsigned) (pmm_total_frames() >> 8));

    pit_init();
    time_init(rtc_read_time());
    random_init();
    keyboard_start();
    serial_enable_input();
    net_init();
    usb_init();
    irq_enable();

    blk_init();
    /* A USB disk takes its time */
    if (usb_present())
        sched_wait(blk_root_found, ROOT_WAIT * BUTOS_HZ);
    if (!blk_root_found())
        panic("the disk with the root filesystem is not there, or is of a kind without a driver");
    err = vfs_init();
    if (err)
        panic("can't mount the root filesystem (error %d)", -err);
    proc_start_init(INIT_PATH);
    sched_idle();
}
