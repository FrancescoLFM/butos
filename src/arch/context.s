# Kernel context switch. A suspended thread keeps its callee-saved
# registers on its kernel stack and the stack pointer in struct thread.

    .code32
    .text

# void switch_context(uint32_t *save_esp, uint32_t new_esp)
    .global switch_context
switch_context:
    mov     4(%esp), %eax
    mov     8(%esp), %edx
    push    %ebp
    push    %ebx
    push    %esi
    push    %edi
    mov     %esp, (%eax)
    mov     %edx, %esp
    pop     %edi
    pop     %esi
    pop     %ebx
    pop     %ebp
    ret

# First return of a new thread (fork, thread_create, init): its kernel stack
# holds a trapframe right above this return address
    .global fork_trampoline
fork_trampoline:
    call    schedule_tail
    push    %esp
    call    return_to_user
    add     $4, %esp
    jmp     trap_return
