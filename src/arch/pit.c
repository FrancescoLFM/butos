#include <arch/pit.h>
#include <arch/idt.h>
#include <include/asm.h>
#include <proc/sched.h>
#include <proc/timer.h>

#define PIT_FREQ        1193182
#define PIT_CHANNEL0    0x40
#define PIT_COMMAND     0x43

volatile uint32_t ticks = 0;

static void pit_handler(struct trapframe *tf)
{
    ticks++;
    sched_tick(tf);
    timers_run();
}

void pit_init(void)
{
    uint32_t divisor = (PIT_FREQ + BUTOS_HZ / 2) / BUTOS_HZ;

    /* Channel 0, lobyte/hibyte, rate generator */
    outb(PIT_COMMAND, 0x34);
    outb(PIT_CHANNEL0, divisor & 0xFF);
    outb(PIT_CHANNEL0, (divisor >> 8) & 0xFF);
    irq_set_handler(0, pit_handler);
}

/* CLOCK_REALTIME = realtime_base + ticks / BUTOS_HZ */
static uint32_t realtime_base;

void time_init(uint32_t boot_epoch)
{
    realtime_base = boot_epoch - ticks / BUTOS_HZ;
}

void time_monotonic(struct timespec *ts)
{
    uint32_t t = ticks;

    ts->tv_sec = (__b_time_t) (t / BUTOS_HZ);
    ts->tv_nsec = (long) (t % BUTOS_HZ) * (1000000000L / BUTOS_HZ);
}

void time_realtime(struct timespec *ts)
{
    time_monotonic(ts);
    ts->tv_sec += (__b_time_t) realtime_base;
}

uint32_t time_now(void)
{
    return realtime_base + ticks / BUTOS_HZ;
}

void time_set_realtime(const struct timespec *ts)
{
    realtime_base = (uint32_t) ts->tv_sec - ticks / BUTOS_HZ;
}
