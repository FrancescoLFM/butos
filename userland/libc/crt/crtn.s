# Epilogues of _init/_fini (see crti.s)

    .section .init, "ax", @progbits
    leave
    ret

    .section .fini, "ax", @progbits
    leave
    ret

    .section .note.GNU-stack, "", @progbits
