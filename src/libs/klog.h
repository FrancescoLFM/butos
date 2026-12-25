#ifndef KLOG_H
#define KLOG_H

#include <include/def.h>

/* Ring buffer with everything the kernel printed (dmesg), mirrored on the serial port */

#define KLOG_SIZE   (16 * 1024)

void klog_putc(char c);
/* Copies the oldest-first log into buffer, returns the bytes copied; clear empties it */
size_t klog_read(char *buffer, size_t size, int clear);

#endif
