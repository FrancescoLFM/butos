#ifndef _SETJMP_H
#define _SETJMP_H

#include <features.h>

__BEGIN_DECLS

/* ebx, esi, edi, ebp, esp, eip */
typedef unsigned long __jmp_regs[6];

typedef struct __jmp_buf_tag {
    __jmp_regs      __regs;
    int             __saved;    /* sigsetjmp: mask saved */
    unsigned long   __mask;
} jmp_buf[1];

typedef jmp_buf sigjmp_buf;

int     setjmp(jmp_buf) __b_returns_twice;
int     _setjmp(jmp_buf) __b_returns_twice;
int     sigsetjmp(sigjmp_buf, int) __b_returns_twice;
__b_noreturn void longjmp(jmp_buf, int);
__b_noreturn void _longjmp(jmp_buf, int);
__b_noreturn void siglongjmp(sigjmp_buf, int);

__END_DECLS

#endif
