# Prologues of _init/_fini: the bodies are the .init/.fini sections of the
# linked objects, the epilogues are in crtn.s (linked last).

    .section .init, "ax", @progbits
    .globl _init
    .type _init, @function
_init:
    pushl %ebp
    movl %esp, %ebp
    subl $8, %esp

    .section .fini, "ax", @progbits
    .globl _fini
    .type _fini, @function
_fini:
    pushl %ebp
    movl %esp, %ebp
    subl $8, %esp

    .section .note.GNU-stack, "", @progbits
