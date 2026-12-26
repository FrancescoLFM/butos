#ifndef LIBS_RANDOM_H
#define LIBS_RANDOM_H

#include <include/def.h>

/*
 * Random numbers fit for keys: ChaCha20 seeded from a pool, a BLAKE2s hash of
 * everything unpredictable that is seen: RDRAND if the CPU has it, the jitter
 * of the time stamp counter (measured at boot) and the time of every interrupt.
 */

/* Fills the pool; called once at boot, before anything asks for numbers */
void random_init(void);
void random_bytes(void *buf, size_t n);
uint32_t random_next(void);
/* Adds data to the pool: it can't make the numbers more predictable */
void random_mix(const void *data, size_t n);
/* Adds the time of an interrupt; cheap */
void random_event(uint32_t what);

#endif
