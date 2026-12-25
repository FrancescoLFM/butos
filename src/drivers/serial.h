#ifndef SERIAL_H
#define SERIAL_H

#include <include/def.h>

/* COM1 at 115200 8N1: kernel log mirror and second console (QEMU -serial stdio) */

#define SERIAL_COM1     0x3F8

/* Returns 0 if the port answered the loopback test */
int serial_init(void);
int serial_present(void);
/* serial_putc turns '\n' into CR LF, serial_write sends bytes as they are */
void serial_putc(char c);
void serial_write(const char *buf, size_t n);
/* -1 if no byte is waiting */
int serial_getc(void);
/* Feeds received bytes to the terminals from the COM1 interrupt */
void serial_enable_input(void);

#endif
