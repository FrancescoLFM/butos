#include <drivers/input/input.h>
#include <arch/cpu.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <fs/vfs.h>
#include <mm/kheap.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>

#define QUEUE_SIZE      256     /* events, a power of two */

/* An open file: a ring of events between tail and head. Readers see up to
   `packet`, the end of the last complete packet */
struct input_client {
    struct input_dev *dev;
    struct input_client *next;
    int clock;
    unsigned head, packet, tail;
    struct wait_queue wait;
    struct input_event queue[QUEUE_SIZE];
};

static struct input_dev *devs[INPUT_DEVS_MAX];

struct input_dev input_keyboard = {
    .name = "all keyboards",
    .phys = "keyboard",
    .id = { .bustype = BUS_VIRTUAL, .vendor = 1, .product = 1 },
};
struct input_dev input_mouse = {
    .name = "all pointers",
    .phys = "mouse",
    .id = { .bustype = BUS_VIRTUAL, .vendor = 1, .product = 2 },
    .axis = { { .maximum = INPUT_ALL_RANGE }, { .maximum = INPUT_ALL_RANGE } },
};

/* The leds of all the keyboards are the same */
static void set_all_leds(struct input_dev *all)
{
    for (int i = 0; i < INPUT_DEVS_MAX; i++) {
        struct input_dev *dev = devs[i];

        if (dev == NULL || dev->all != all || dev->set_leds == NULL || dev->led_on == all->led_on)
            continue;
        dev->led_on = all->led_on;
        dev->set_leds(dev);
    }
}

void input_init(void)
{
    static const uint8_t evs[] = { EV_SYN, EV_KEY, EV_REL, EV_ABS };

    /* They have to say now what any device may bring later */
    input_set_bit(input_keyboard.ev, EV_SYN);
    input_set_bit(input_keyboard.ev, EV_KEY);
    input_set_bit(input_keyboard.ev, EV_LED);
    input_set_bit(input_keyboard.ev, EV_REP);
    for (unsigned code = KEY_ESC; code < BTN_MISC; code++)
        input_set_bit(input_keyboard.key, code);
    for (unsigned led = LED_NUML; led <= LED_SCROLLL; led++)
        input_set_bit(input_keyboard.led, led);
    input_keyboard.set_leds = set_all_leds;

    for (size_t i = 0; i < ARR_SIZE(evs); i++)
        input_set_bit(input_mouse.ev, evs[i]);
    for (unsigned code = BTN_LEFT; code <= BTN_TASK; code++)
        input_set_bit(input_mouse.key, code);
    input_set_bit(input_mouse.rel, REL_X);
    input_set_bit(input_mouse.rel, REL_Y);
    input_set_bit(input_mouse.rel, REL_WHEEL);
    input_set_bit(input_mouse.rel, REL_HWHEEL);
    input_set_bit(input_mouse.abs, ABS_X);
    input_set_bit(input_mouse.abs, ABS_Y);
}

int input_register(struct input_dev *dev)
{
    int n;

    for (n = 0; n < INPUT_DEVS_MAX && devs[n] != NULL; n++)
        ;
    if (n == INPUT_DEVS_MAX)
        return -ENOSPC;
    input_set_bit(dev->ev, EV_SYN);
    printk("input: event%d: %s\n", n, dev->name);
    devs[n] = dev;
    if (dev->all != NULL && dev->set_leds != NULL && dev->all->led_on != 0) {
        dev->led_on = dev->all->led_on;
        dev->set_leds(dev);
    }

    return 0;
}

void input_unregister(struct input_dev *dev)
{
    uint32_t flags = irq_save();
    int released = 0;

    for (unsigned code = 0; code < KEY_CNT; code++)
        if (input_test_bit(dev->key_down, code)) {
            input_key(dev, code, 0);
            released = 1;
        }
    if (released)
        input_sync(dev);
    for (int i = 0; i < INPUT_DEVS_MAX; i++)
        if (devs[i] == dev) {
            devs[i] = NULL;
            printk("input: event%d: gone\n", i);
        }
    /* Whoever has it open finds out by reading */
    for (struct input_client *c = dev->clients; c != NULL; c = c->next) {
        c->dev = NULL;
        wake_up(&c->wait);
    }
    dev->clients = NULL;
    dev->grab = NULL;
    wake_up(&poll_wait);
    irq_restore(flags);
}

int input_exists(int n)
{
    return n >= 0 && n < INPUT_DEVS_MAX && devs[n] != NULL;
}

/* ---- events ---- */

static void enqueue(struct input_client *c, unsigned type, unsigned code, int value)
{
    struct input_event *e;
    struct timespec ts;

    if (c->clock == CLOCK_MONOTONIC)
        time_monotonic(&ts);
    else
        time_realtime(&ts);

    /* Too slow: what it has not read is lost, and it is told to ask for the state again */
    if (c->head - c->tail >= QUEUE_SIZE - 1) {
        c->tail = c->packet = c->head;
        e = &c->queue[c->head++ % QUEUE_SIZE];
        *e = (struct input_event) { { ts.tv_sec, ts.tv_nsec / 1000 }, EV_SYN, SYN_DROPPED, 0 };
    }
    e = &c->queue[c->head++ % QUEUE_SIZE];
    *e = (struct input_event) { { ts.tv_sec, ts.tv_nsec / 1000 }, (uint16_t) type, (uint16_t) code, value };
    if (type == EV_SYN && code == SYN_REPORT) {
        c->packet = c->head;
        wake_up(&c->wait);
        wake_up(&poll_wait);
    }
}

static void deliver(struct input_dev *dev, unsigned type, unsigned code, int value)
{
    if (type == EV_ABS && code < INPUT_AXES)
        dev->axis[code].value = value;
    for (struct input_client *c = dev->clients; c != NULL; c = c->next)
        if (dev->grab == NULL || dev->grab == c)
            enqueue(c, type, code, value);
}

/* Every device has its own idea of the size of the screen */
static int scale(const struct input_absinfo *axis, int value)
{
    unsigned range = (unsigned) (axis->maximum - axis->minimum);

    if (range == 0 || value <= axis->minimum)
        return 0;
    if (value >= axis->maximum)
        return INPUT_ALL_RANGE;

    return (int) ((uint64_t) (unsigned) (value - axis->minimum) * INPUT_ALL_RANGE / range);
}

static void set_key(struct input_dev *dev, unsigned code, int value)
{
    if (value)
        input_set_bit(dev->key_down, code);
    else
        dev->key_down[code / 32] &= ~(1u << (code % 32));
}

void input_event(struct input_dev *dev, unsigned type, unsigned code, int value)
{
    struct input_dev *all = dev->all;

    deliver(dev, type, code, value);
    if (all == NULL || dev->grab != NULL)
        return;
    if (type == EV_ABS && code < INPUT_AXES)
        value = scale(&dev->axis[code], value);
    else if (type == EV_KEY)
        set_key(all, code, value);
    deliver(all, type, code, value);
}

void input_key(struct input_dev *dev, unsigned code, int pressed)
{
    int down = input_test_bit(dev->key_down, code);

    if (!pressed && !down)
        return;
    set_key(dev, code, pressed);
    input_event(dev, EV_KEY, code, pressed ? (down ? 2 : 1) : 0);
}

void input_sync(struct input_dev *dev)
{
    input_event(dev, EV_SYN, SYN_REPORT, 0);
}

/* ---- /dev/input/event<n> ---- */

static ssize_t input_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct input_client *c = f->priv;
    struct input_event *out = buf;
    size_t count = 0;
    uint32_t flags;

    (void) pos;
    n /= sizeof(*out);
    if (n == 0)
        return -EINVAL;
    flags = irq_save();
    while (c->tail == c->packet) {
        int err;

        if (c->dev == NULL) {
            irq_restore(flags);
            return -ENODEV;
        }
        if (f->flags & O_NONBLOCK) {
            irq_restore(flags);
            return -EAGAIN;
        }
        err = sleep_on(&c->wait, 0);
        if (err == -EINTR) {
            irq_restore(flags);
            return -ERESTARTSYS;
        }
    }
    while (count < n && c->tail != c->packet)
        out[count++] = c->queue[c->tail++ % QUEUE_SIZE];
    irq_restore(flags);

    return (ssize_t) (count * sizeof(*out));
}

/* Only leds can be written */
static ssize_t input_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct input_client *c = f->priv;
    struct input_dev *dev = c->dev;
    const struct input_event *e = buf;
    size_t count = n / sizeof(*e);
    uint32_t leds;

    (void) pos;
    if (dev == NULL)
        return -ENODEV;
    leds = dev->led_on;
    if (count == 0)
        return -EINVAL;
    for (size_t i = 0; i < count; i++) {
        if (e[i].type != EV_LED || e[i].code >= LED_CNT || !input_test_bit(dev->led, e[i].code))
            continue;
        if (e[i].value)
            leds |= 1u << e[i].code;
        else
            leds &= ~(1u << e[i].code);
    }
    if (leds != dev->led_on) {
        dev->led_on = leds;
        if (dev->set_leds != NULL)
            dev->set_leds(dev);
    }

    return (ssize_t) (count * sizeof(*e));
}

/* Copies as much as the caller has room for, returns how much */
static int put(unsigned long arg, size_t room, const void *data, size_t size)
{
    size = MIN(size, room);

    return copy_to_user((void *) arg, data, size) ? -EFAULT : (int) size;
}

static int put_string(unsigned long arg, size_t room, const char *s)
{
    return s == NULL ? -ENOENT : put(arg, room, s, strlen(s) + 1);
}

static int input_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    static const uint32_t none[INPUT_BITS(KEY_CNT)];
    struct input_client *c = f->priv;
    struct input_dev *dev = c->dev;
    size_t size = (request >> 16) & 0x3FFF;
    unsigned nr = request & 0xFF;
    int value;

    if (dev == NULL)
        return -ENODEV;
    switch (request) {
    case EVIOCGVERSION:
        value = EV_VERSION;
        return copy_to_user((void *) arg, &value, sizeof(value)) ? -EFAULT : 0;
    case EVIOCGID:
        return copy_to_user((void *) arg, &dev->id, sizeof(dev->id)) ? -EFAULT : 0;
    case EVIOCGRAB:
        if (arg) {
            if (dev->grab != NULL)
                return -EBUSY;
            dev->grab = c;
        } else {
            if (dev->grab != c)
                return -EINVAL;
            dev->grab = NULL;
        }
        return 0;
    case EVIOCSCLOCKID:
        if (copy_from_user(&value, (void *) arg, sizeof(value)))
            return -EFAULT;
        if (value != CLOCK_REALTIME && value != CLOCK_MONOTONIC)
            return -EINVAL;
        c->clock = value;
        return 0;
    case FIONREAD:
        value = (int) ((c->packet - c->tail) * sizeof(struct input_event));
        return copy_to_user((void *) arg, &value, sizeof(value)) ? -EFAULT : 0;
    }

    /* Requests with the size of the caller's buffer in them */
    if ((request >> 30) != 2 || ((request >> 8) & 0xFF) != 'E')
        return -ENOTTY;
    switch (nr) {
    case 0x06:
        return put_string(arg, size, dev->name);
    case 0x07:
        return put_string(arg, size, dev->phys);
    case 0x08:
        return -ENOENT;
    case 0x09:
        return put(arg, size, none, sizeof(uint32_t));
    case 0x18:
        return put(arg, size, dev->key_down, sizeof(dev->key_down));
    case 0x19:
        return put(arg, size, &dev->led_on, sizeof(dev->led_on));
    case 0x1a:
    case 0x1b:
        return put(arg, size, none, sizeof(uint32_t));
    case 0x20 + EV_SYN:
        return put(arg, size, dev->ev, sizeof(dev->ev));
    case 0x20 + EV_KEY:
        return put(arg, size, dev->key, sizeof(dev->key));
    case 0x20 + EV_REL:
        return put(arg, size, dev->rel, sizeof(dev->rel));
    case 0x20 + EV_ABS:
        return put(arg, size, dev->abs, sizeof(dev->abs));
    case 0x40 + ABS_X:
    case 0x40 + ABS_Y:
        if (!input_test_bit(dev->abs, nr - 0x40))
            return -EINVAL;
        return put(arg, size, &dev->axis[nr - 0x40], sizeof(dev->axis[0]));
    case 0x20 + EV_LED:
        return put(arg, size, dev->led, sizeof(dev->led));
    default:
        if (nr > 0x20 && nr < 0x20 + EV_CNT)
            return put(arg, size, none, 8);
        return -EINVAL;
    }
}

static int input_poll(struct file *f, int events)
{
    struct input_client *c = f->priv;

    if (c->dev == NULL)
        return (events & POLLIN) | POLLERR | POLLHUP;

    return events & (POLLOUT | (c->tail != c->packet ? POLLIN : 0));
}

static void input_close(struct file *f)
{
    struct input_client *c = f->priv, **p;
    struct input_dev *dev = c->dev;
    uint32_t flags = irq_save();

    if (dev != NULL) {
        if (dev->grab == c)
            dev->grab = NULL;
        for (p = &dev->clients; *p != c; p = &(*p)->next)
            ;
        *p = c->next;
    }
    irq_restore(flags);
    kfree(c);
}

static const struct file_ops input_file_ops = {
    .read = input_read,
    .write = input_write,
    .ioctl = input_ioctl,
    .poll = input_poll,
    .stat = vnode_file_stat,
    .close = input_close,
};

int input_open(int n, struct file *f)
{
    return input_exists(n) ? input_open_dev(devs[n], f) : -ENXIO;
}

int input_open_dev(struct input_dev *dev, struct file *f)
{
    struct input_client *c;
    uint32_t flags;

    c = kcalloc(1, sizeof(*c));
    if (c == NULL)
        return -ENOMEM;
    c->dev = dev;
    c->clock = CLOCK_REALTIME;
    f->ops = &input_file_ops;
    f->priv = c;
    flags = irq_save();
    c->next = c->dev->clients;
    c->dev->clients = c;
    irq_restore(flags);

    return 0;
}
