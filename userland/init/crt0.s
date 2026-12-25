# Entry point of the temporary init: argc, argv and envp are on the stack
# (System V i386 layout), main's return value goes to SYS_exit.

    .text
    .global _start
_start:
    xor     %ebp, %ebp
    mov     (%esp), %eax
    lea     4(%esp), %ebx
    lea     8(%esp, %eax, 4), %ecx
    and     $-16, %esp
    sub     $4, %esp
    push    %ecx
    push    %ebx
    push    %eax
    call    main
    mov     %eax, %ebx
    mov     $1, %eax
    int     $0x80
1:
    jmp     1b

# Signal handler return: SYS_sigreturn with the stack left as the handler returned it
    .global sig_restorer
sig_restorer:
    mov     $44, %eax
    int     $0x80
