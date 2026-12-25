#ifndef PIC_H
#define PIC_H

#include <include/def.h>

#define PIC1            0x20
#define PIC2            0xA0
#define COMMAND         0x00
#define DATA            0x01

#define ICW1_ICW4       0x01
#define ICW1_INIT       0x10
#define ICW4_8086       0x01

#define EOI             0x20

/* Remaps the master PIC to offset1 and the slave to offset2, mask bit set = line disabled */
void remap_pic(uint8_t offset1, uint8_t offset2, uint16_t mask);
void end_of_interrupt(uint8_t pic);

#endif
