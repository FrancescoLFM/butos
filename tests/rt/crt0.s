# Entry point of the raw-syscall test programs: main(argc, argv, envp),
# its return value goes to SYS_exit.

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
    call    rt_start
    mov     %eax, %ebx
    mov     $1, %eax
    int     $0x80
1:
    jmp     1b

# Signal handler return (SA_RESTORER): SYS_sigreturn, stack untouched
    .global rt_restorer
rt_restorer:
    mov     $44, %eax
    int     $0x80
