#ifndef ARCH_FPU_H
#define ARCH_FPU_H

#include <include/def.h>

/* Size of an FXSAVE area (16-byte aligned) */
#define FPU_STATE_SIZE  512

/* Enables x87/SSE for user code and captures the initial state */
void fpu_init(void);
void fpu_save(void *area);
void fpu_restore(void *area);
/* Copies the state of a freshly initialized FPU into area */
void fpu_init_state(void *area);
/* Makes a user-supplied area safe to restore (reserved MXCSR bits) */
void fpu_sanitize(void *area);

#endif
