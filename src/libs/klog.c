#include <libs/klog.h>
#include <drivers/serial.h>

static char klog_buf[KLOG_SIZE];
/* Total bytes ever written: the ring holds the last KLOG_SIZE of them */
static size_t klog_head = 0;
static size_t klog_start = 0;

void klog_putc(char c)
{
    klog_buf[klog_head % KLOG_SIZE] = c;
    klog_head++;
    if (klog_head - klog_start > KLOG_SIZE)
        klog_start = klog_head - KLOG_SIZE;
    serial_putc(c);
}

size_t klog_read(char *buffer, size_t size, int clear)
{
    size_t n = 0;

    for (size_t i = klog_start; i < klog_head && n < size; i++)
        buffer[n++] = klog_buf[i % KLOG_SIZE];
    if (clear)
        klog_start = klog_head;

    return n;
}
