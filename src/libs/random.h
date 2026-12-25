#ifndef LIBS_RANDOM_H
#define LIBS_RANDOM_H

#include <include/def.h>

/* xorshift64* generator behind /dev/random, reseeded with the time stamp
   counter: unpredictable enough for ports and sequence numbers, not for keys */
uint32_t random_next(void);
/* Mixes v into the state */
void random_mix(uint64_t v);

#endif
