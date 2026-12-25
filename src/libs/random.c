#include <libs/random.h>
#include <arch/cpu.h>
#include <arch/pit.h>

static uint64_t state;

static uint64_t rdtsc(void)
{
    uint32_t lo, hi;

    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t) hi << 32) | lo;
}

void random_mix(uint64_t v)
{
    uint32_t flags = irq_save();

    state ^= v + 0x9E3779B97F4A7C15ULL + (state << 6) + (state >> 2);
    if (state == 0)
        state = 0x853C49E6748FEA9BULL;
    irq_restore(flags);
}

uint32_t random_next(void)
{
    uint32_t flags = irq_save(), r;

    random_mix(rdtsc() ^ ((uint64_t) ticks << 32));
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    r = (uint32_t) ((state * 0x2545F4914F6CDD1DULL) >> 32);
    irq_restore(flags);

    return r;
}
