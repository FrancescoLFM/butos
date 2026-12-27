// Code by Giovanni Zaccaria

#include <arch/pic.h>
#include <include/asm.h>

static void pic_send_command(uint8_t pic, uint8_t command)
{
    outb(pic | COMMAND, command);
    io_delay();
}

static void pic_send_data(uint8_t pic, uint8_t data)
{
    outb(pic | DATA, data);
    io_delay();
}

void remap_pic(uint8_t offset1, uint8_t offset2, uint16_t mask)
{
    pic_send_command(PIC1, ICW1_INIT | ICW1_ICW4);
    pic_send_command(PIC2, ICW1_INIT | ICW1_ICW4);

    /* Vector offsets */
    pic_send_data(PIC1, offset1);
    pic_send_data(PIC2, offset2);

    /* The slave is chained on IRQ 2 */
    pic_send_data(PIC1, 4);
    pic_send_data(PIC2, 2);

    pic_send_data(PIC1, ICW4_8086);
    pic_send_data(PIC2, ICW4_8086);

    pic_send_data(PIC1, LOW_OFFSET(mask));
    pic_send_data(PIC2, HIGH_OFFSET(mask));
}

void end_of_interrupt(uint8_t pic)
{
    outb(pic | COMMAND, EOI);
}
