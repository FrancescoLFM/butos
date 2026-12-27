#include <libs/print.h>
#include <libs/klog.h>
#include <drivers/console.h>
#include <arch/cpu.h>
#include <stdarg.h>

static const char digits[] = "0123456789abcdef";
static const char digits_upper[] = "0123456789ABCDEF";

int putc_c(uint8_t color, int c)
{
    uint32_t flags;

    if (c == 0)
        return 0;
    flags = irq_save();
    klog_putc((char) c);
    console_putc(color, (char) c);
    irq_restore(flags);

    return (unsigned char) c;
}

int puts_c(uint8_t color, const char* string)
{
    int count = 0;

    while (*string) {
        putc_c(color, *string++);
        count++;
    }

    return count;
}

int putc(int c)
{
    return putc_c(STD_COLOR, c);
}

int puts(const char* str)
{
    return puts_c(STD_COLOR, str);
}

int base_convert(char *buffer, size_t size, uint32_t num, uint32_t base)
{
    char tmp[33];
    int len = 0;

    if (base < 2 || base > 16 || size < 2)
        return -1;
    do {
        tmp[len++] = digits[num % base];
        num /= base;
    } while (num);
    if ((size_t) len >= size)
        return -1;
    for (int i = 0; i < len; i++)
        buffer[i] = tmp[len - 1 - i];
    buffer[len] = '\0';

    return len;
}

static int out_pad(print_out_t out, void *ctx, char c, int n)
{
    for (int i = 0; i < n; i++)
        out(ctx, c);

    return n > 0 ? n : 0;
}

int vprintk_out(print_out_t out, void *ctx, const char *str, va_list list)
{
    char buffer[34];
    const char *s;
    int count = 0;

    while (*str) {
        int left = 0, zero = 0, width = 0, len, neg = 0;
        uint32_t num, base = 10;
        const char *set = digits;
        char opt;

        if (*str != '%') {
            out(ctx, *str++);
            count++;
            continue;
        }
        str++;
        for (;; str++) {
            if (*str == '-')
                left = 1;
            else if (*str == '0')
                zero = 1;
            else
                break;
        }
        while (*str >= '0' && *str <= '9')
            width = width * 10 + (*str++ - '0');
        while (*str == 'l' || *str == 'z')
            str++;
        opt = *str;
        if (opt == '\0')
            break;
        str++;

        switch (opt) {
        case '%':
            out(ctx, '%');
            count++;
            continue;
        case 'c':
            buffer[0] = (char) va_arg(list, int);
            buffer[1] = '\0';
            s = buffer;
            zero = 0;
            break;
        case 's':
            s = va_arg(list, const char *);
            if (s == NULL)
                s = "(null)";
            zero = 0;
            break;
        case 'p':
            out(ctx, '0');
            out(ctx, 'x');
            count += 2;
            num = va_arg(list, uint32_t);
            base = 16;
            zero = 1;
            width = 8;
            base_convert(buffer, sizeof(buffer), num, base);
            s = buffer;
            break;
        case 'd':
        case 'i':
        case 'u':
        case 'x':
        case 'X':
        case 'o':
        case 'b':
            num = va_arg(list, uint32_t);
            if (opt == 'x' || opt == 'X')
                base = 16;
            else if (opt == 'o')
                base = 8;
            else if (opt == 'b')
                base = 2;
            if ((opt == 'd' || opt == 'i') && (int32_t) num < 0) {
                neg = 1;
                num = (uint32_t) -(int32_t) num;
            }
            if (opt == 'X')
                set = digits_upper;
            {
                char tmp[33];
                int n = 0;
                do {
                    tmp[n++] = set[num % base];
                    num /= base;
                } while (num);
                for (int i = 0; i < n; i++)
                    buffer[i] = tmp[n - 1 - i];
                buffer[n] = '\0';
            }
            s = buffer;
            break;
        default:
            out(ctx, '%');
            out(ctx, opt);
            count += 2;
            continue;
        }

        len = 0;
        while (s[len])
            len++;
        width -= len + neg;
        if (!left && !zero)
            count += out_pad(out, ctx, ' ', width);
        if (neg) {
            out(ctx, '-');
            count++;
        }
        if (!left && zero)
            count += out_pad(out, ctx, '0', width);
        for (int i = 0; i < len; i++)
            out(ctx, s[i]);
        count += len;
        if (left)
            count += out_pad(out, ctx, ' ', width);
    }

    return count;
}

static void console_out(void *ctx, char c)
{
    putc_c(*(uint8_t *) ctx, c);
}

int vprintk_c(uint8_t color, char *str, va_list list)
{
    return vprintk_out(console_out, &color, str, list);
}

int printk_c(uint8_t color, char *str, ...)
{
    va_list list;
    int ret;

    va_start(list, str);
    ret = vprintk_c(color, str, list);
    va_end(list);

    return ret;
}

int printk(char *str, ...)
{
    va_list list;
    int ret;

    va_start(list, str);
    ret = vprintk_c(STD_COLOR, str, list);
    va_end(list);

    return ret;
}

struct buf_ctx {
    char *buf;
    size_t size;
    size_t len;
};

static void buf_out(void *ctx, char c)
{
    struct buf_ctx *b = ctx;

    if (b->len + 1 < b->size)
        b->buf[b->len] = c;
    b->len++;
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list list)
{
    struct buf_ctx ctx = { buf, size, 0 };

    vprintk_out(buf_out, &ctx, fmt, list);
    if (size > 0)
        buf[ctx.len < size ? ctx.len : size - 1] = '\0';

    return (int) ctx.len;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list list;
    int ret;

    va_start(list, fmt);
    ret = kvsnprintf(buf, size, fmt, list);
    va_end(list);

    return ret;
}
