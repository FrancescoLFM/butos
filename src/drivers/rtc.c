#include <drivers/rtc.h>
#include <include/asm.h>

#define CMOS_ADDR   0x70
#define CMOS_DATA   0x71

static uint8_t cmos_read(uint8_t reg)
{
    /* Bit 7 keeps NMIs disabled */
    outb(CMOS_ADDR, 0x80 | reg);
    io_delay();
    return inb(CMOS_DATA);
}

uint32_t cmos_memory_size(void)
{
    uint32_t above_16m = cmos_read(0x34) | ((uint32_t) cmos_read(0x35) << 8);
    uint32_t above_1m = cmos_read(0x30) | ((uint32_t) cmos_read(0x31) << 8);

    if (above_16m)
        return 16 * 1024 * 1024 + above_16m * 64 * 1024;

    return 1024 * 1024 + above_1m * 1024;
}

static uint32_t bcd(uint32_t v)
{
    return (v & 0x0F) + (v >> 4) * 10;
}

/* Days from 1970-01-01 to y-m-d (proleptic Gregorian) */
static uint32_t days_from_civil(int y, int m, int d)
{
    int era, yoe, doy, doe;

    y -= m <= 2;
    era = y / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return (uint32_t) (era * 146097 + doe - 719468);
}

uint32_t civil_to_time(const struct rtc_civil *c)
{
    return days_from_civil(c->year, c->month, c->day) * 86400 +
           (uint32_t) (c->hour * 3600 + c->minute * 60 + c->second);
}

void time_to_civil(uint32_t t, struct rtc_civil *c)
{
    uint32_t days = t / 86400, secs = t % 86400;
    int z = (int) days + 719468;
    int era = z / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;

    c->day = doy - (153 * mp + 2) / 5 + 1;
    c->month = mp < 10 ? mp + 3 : mp - 9;
    c->year = yoe + era * 400 + (c->month <= 2);
    c->hour = (int) (secs / 3600);
    c->minute = (int) (secs / 60 % 60);
    c->second = (int) (secs % 60);
}

uint32_t rtc_read_time(void)
{
    uint32_t sec, min, hour, day, mon, year, century, status;
    uint32_t prev_sec;

    /* Read twice until two reads agree, outside of an update */
    do {
        while (cmos_read(0x0A) & 0x80)
            ;
        sec = cmos_read(0x00);
        min = cmos_read(0x02);
        hour = cmos_read(0x04);
        day = cmos_read(0x07);
        mon = cmos_read(0x08);
        year = cmos_read(0x09);
        century = cmos_read(0x32);
        while (cmos_read(0x0A) & 0x80)
            ;
        prev_sec = cmos_read(0x00);
    } while (prev_sec != sec);

    status = cmos_read(0x0B);
    if (!(status & 0x04)) {
        sec = bcd(sec);
        min = bcd(min);
        hour = bcd(hour & 0x7F) | (hour & 0x80);
        day = bcd(day);
        mon = bcd(mon);
        year = bcd(year);
        century = bcd(century);
    }
    if (!(status & 0x02) && (hour & 0x80))
        hour = ((hour & 0x7F) + 12) % 24;
    hour &= 0x7F;
    if (century < 19 || century > 30)
        century = 20;
    year += century * 100;

    return days_from_civil((int) year, (int) mon, (int) day) * 86400 + hour * 3600 + min * 60 + sec;
}
