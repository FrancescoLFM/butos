# Copies between kernel and user memory. A page fault inside
# [uaccess_start, uaccess_end) that demand paging can't resolve makes the
# fault handler resume at uaccess_fault (uaccess_fixup), which returns
# -EFAULT: both functions push the same registers, so it can unwind either.

    .code32
    .text

    .global __copy_user
    .global __strncpy_user
    .global uaccess_start
    .global uaccess_end
    .global uaccess_fault

# int __copy_user(void *dst, const void *src, size_t n): 0 or -EFAULT
__copy_user:
    push    %esi
    push    %edi
    mov     12(%esp), %edi
    mov     16(%esp), %esi
    mov     20(%esp), %ecx
uaccess_start:
    rep movsb
    xor     %eax, %eax
    pop     %edi
    pop     %esi
    ret

# long __strncpy_user(char *dst, const char *src, size_t max): length of the
# string (without its NUL, which is copied too), max if there is no NUL in
# the first max bytes, -EFAULT
__strncpy_user:
    push    %esi
    push    %edi
    mov     12(%esp), %edi
    mov     16(%esp), %esi
    mov     20(%esp), %ecx
    xor     %edx, %edx
1:
    cmp     %ecx, %edx
    jae     2f
    movb    (%esi, %edx), %al
    movb    %al, (%edi, %edx)
    test    %al, %al
    jz      2f
    inc     %edx
    jmp     1b
2:
    mov     %edx, %eax
    pop     %edi
    pop     %esi
    ret
uaccess_end:

uaccess_fault:
    mov     $-14, %eax
    pop     %edi
    pop     %esi
    ret
