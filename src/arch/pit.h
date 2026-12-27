#ifndef ARCH_PIT_H
#define ARCH_PIT_H

#include <include/def.h>
#include <butos/time.h>

/* Timer ticks since boot, BUTOS_HZ per second */
extern volatile uint32_t ticks;

/* Programs channel 0 of the PIT at BUTOS_HZ and installs the tick handler */
void pit_init(void);

/* Wall clock: CMOS time read at boot plus the ticks since then */
void time_init(uint32_t boot_epoch);
uint32_t time_now(void);
void time_realtime(struct timespec *ts);
void time_monotonic(struct timespec *ts);
void time_set_realtime(const struct timespec *ts);

#endif
