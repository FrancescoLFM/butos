# setjmp/longjmp and the signal mask variants.
# jmp_buf layout (see <setjmp.h>): ebx, esi, edi, ebp, esp, eip, saved, mask

    .text
    .globl setjmp
    .globl _setjmp
    .type setjmp, @function
    .type _setjmp, @function
setjmp:
_setjmp:
    movl 4(%esp), %eax
    movl %ebx, 0(%eax)
    movl %esi, 4(%eax)
    movl %edi, 8(%eax)
    movl %ebp, 12(%eax)
    leal 4(%esp), %ecx          # esp after return
    movl %ecx, 16(%eax)
    movl (%esp), %ecx           # return address
    movl %ecx, 20(%eax)
    movl $0, 24(%eax)
    xorl %eax, %eax
    ret
    .size setjmp, . - setjmp

    .globl longjmp
    .globl _longjmp
    .type longjmp, @function
    .type _longjmp, @function
longjmp:
_longjmp:
    movl 4(%esp), %edx
    movl 8(%esp), %eax
    testl %eax, %eax
    jnz 1f
    incl %eax                   # longjmp(env, 0) returns 1
1:
    movl 0(%edx), %ebx
    movl 4(%edx), %esi
    movl 8(%edx), %edi
    movl 12(%edx), %ebp
    movl 16(%edx), %esp
    jmp *20(%edx)
    .size longjmp, . - longjmp

    # int sigsetjmp(sigjmp_buf env, int savemask)
    .globl sigsetjmp
    .type sigsetjmp, @function
sigsetjmp:
    movl 4(%esp), %eax
    movl %ebx, 0(%eax)
    movl %esi, 4(%eax)
    movl %edi, 8(%eax)
    movl %ebp, 12(%eax)
    leal 4(%esp), %ecx
    movl %ecx, 16(%eax)
    movl (%esp), %ecx
    movl %ecx, 20(%eax)
    movl 8(%esp), %ecx
    movl %ecx, 24(%eax)
    testl %ecx, %ecx
    jz 2f
    # sigprocmask(SIG_BLOCK, NULL, &env->mask) via the raw system call
    pushl %ebx
    leal 28(%eax), %edx
    xorl %ecx, %ecx
    xorl %ebx, %ebx             # SIG_BLOCK
    movl $43, %eax              # SYS_sigprocmask
    int $0x80
    popl %ebx
2:
    xorl %eax, %eax
    ret
    .size sigsetjmp, . - sigsetjmp

    .section .note.GNU-stack, "", @progbits
