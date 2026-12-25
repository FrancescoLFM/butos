#ifndef DRIVERS_RTC_H
#define DRIVERS_RTC_H

#include <include/def.h>

/* Reads the CMOS real time clock: seconds since the Epoch (UTC) */
uint32_t rtc_read_time(void);
/* RAM reported by the CMOS (extended memory registers), in bytes */
uint32_t cmos_memory_size(void);

/* Broken-down UTC time <-> seconds since the Epoch */
struct rtc_civil {
    int year, month, day, hour, minute, second;
};
uint32_t civil_to_time(const struct rtc_civil *c);
void time_to_civil(uint32_t t, struct rtc_civil *c);

#endif
