#ifndef PROC_FUTEX_H
#define PROC_FUTEX_H

#include <include/def.h>
#include <butos/time.h>

/* SYS_futex (<butos/thread.h>) for the current process */
int futex_wait(uintptr_t addr, int val, const struct timespec *deadline, int clock);
int futex_wake(uintptr_t addr, int count);

#endif
