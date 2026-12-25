# Program entry point. The kernel starts a process with the System V i386
# stack: argc, argv[], NULL, envp[], NULL, auxv, strings (doc/design.md).
# __libc_start(main, sp) sets up environ, runs the constructors and calls
# exit(main(argc, argv, envp)).

    .text
    .globl _start
    .type _start, @function
_start:
    xorl %ebp, %ebp             # outermost frame for backtraces
    movl %esp, %eax             # -> argc
    andl $-16, %esp             # the ABI wants a 16 byte aligned stack at calls
    subl $8, %esp
    pushl %eax
    pushl $main
    call __libc_start
    hlt                         # not reached
    .size _start, . - _start

    .section .note.GNU-stack, "", @progbits
