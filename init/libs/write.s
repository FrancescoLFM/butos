    .code16
    .include "include/macro.s"

    .text

    .global puts
# bx = char* string
puts:
start_f
    pusha
    
    mov     %bx, %si
    mov     $0x0E, %ah
    mov     $7, %bx
puts_loop:
    lodsb
    test    %al, %al
    jz      puts_exit
    int     $0x10
    jmp     puts_loop

puts_exit:
    popa 
end_f

    .global printh
# dx = Number to convert: four hexadecimal digits
printh:
    pusha
    mov     $4, %cx
1:
    rol     $4, %dx
    mov     %dl, %al
    and     $0x0F, %al
    add     $'0', %al
    cmp     $'9', %al
    jbe     2f
    add     $('a' - '9' - 1), %al
2:
    mov     $0x0E, %ah
    int     $0x10
    loop    1b
    popa
    ret
