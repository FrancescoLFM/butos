# Signal trampoline: the kernel makes a caught signal's handler return here
# (sa_restorer, installed by sigaction with SA_RESTORER).

    .text
    .globl __restore
    .hidden __restore
    .type __restore, @function
__restore:
    movl $44, %eax              # SYS_sigreturn
    int $0x80
    hlt
    .size __restore, . - __restore

    .section .note.GNU-stack, "", @progbits
