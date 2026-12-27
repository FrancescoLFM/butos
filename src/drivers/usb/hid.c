/*
 * Human interface devices: keyboards, mice, tablets. A device describes its
 * reports with a small language (the report descriptor), so that a driver can
 * find in them what it knows about: here keys, buttons, axes and wheels, which
 * become events of up to two input devices, a keyboard and a pointer.
 * https://www.usb.org/hid
 */
#include <drivers/usb/usb.h>
#include <drivers/input/input.h>
#include <drivers/keyboard.h>
#include <arch/cpu.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <proc/timer.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define DESC_HID            0x21
#define DESC_REPORT         0x22
#define SET_REPORT          0x09
#define SET_IDLE            0x0A
#define SET_PROTOCOL        0x0B
#define OUTPUT_REPORT       2

#define SUBCLASS_BOOT       1
#define PROTOCOL_KEYBOARD   1
#define PROTOCOL_MOUSE      2

#define FIELDS_MAX          512
#define USAGES_MAX          64      /* listed one by one for an item */
#define REPORT_MAX          1024    /* bytes */
#define REPORTS_MAX         8       /* different numbers */
#define STACK_MAX           4       /* Push */

#define REPEAT_DELAY        (BUTOS_HZ * 2 / 5)
#define REPEAT_PERIOD       (BUTOS_HZ / 25)

#define USAGE(page, id)     ((uint32_t) (page) << 16 | (id))
#define PAGE_DESKTOP        0x01
#define PAGE_KEYBOARD       0x07
#define PAGE_LEDS           0x08
#define PAGE_BUTTONS        0x09
#define PAGE_CONSUMER       0x0C

/* Flags of an Input or Output item */
#define ITEM_CONSTANT       BIT(0)
#define ITEM_VARIABLE       BIT(1)
#define ITEM_RELATIVE       BIT(2)

/*
 * A piece of a report: a variable, which is worth something, or an array of
 * the usages that are "on" (the keys held down), numbered from min to max.
 */
struct field {
    uint8_t report;             /* index in reports[] */
    uint8_t size;               /* bits */
    uint8_t array, relative;
    uint16_t bit;               /* where it is */
    uint16_t count;             /* elements of an array */
    int32_t min, max;
    uint32_t usage;             /* of an array: that of min */
    const uint32_t *usages;     /* of an array, if they aren't consecutive */
};

struct report {
    uint8_t id;                 /* 0: the device has only one, without a number */
    uint16_t bits;
    uint8_t *last;              /* the one before, to tell what changed */
};

struct hid {
    struct usb_dev *dev;
    struct hid *next;
    struct usb_pipe *pipe;
    uint8_t iface;

    struct field *fields;
    int nfields;
    struct report reports[REPORTS_MAX];
    int nreports;
    uint8_t *incoming;          /* a report may take more than one packet */
    size_t filled;

    struct input_dev *keyboard, *pointer;

    /* Leds: a report of up to eight bits, with those of the keyboard in this order */
    uint8_t led_report, led_bits, led_bit[3];
    volatile int leds_changed;

    unsigned repeat_code;       /* key that is being held, 0 if none */
    struct timer repeat;
};

static struct hid *hids;

/* ---- what the usages are for Linux ---- */

static const uint8_t keyboard_codes[] = {
    [0x04] = KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
    [0x1E] = KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,
    [0x28] = KEY_ENTER, KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_SPACE, KEY_MINUS, KEY_EQUAL, KEY_LEFTBRACE,
    KEY_RIGHTBRACE, KEY_BACKSLASH, KEY_BACKSLASH, KEY_SEMICOLON, KEY_APOSTROPHE, KEY_GRAVE, KEY_COMMA,
    KEY_DOT, KEY_SLASH, KEY_CAPSLOCK,
    [0x3A] = KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
    [0x46] = KEY_SYSRQ, KEY_SCROLLLOCK, KEY_PAUSE, KEY_INSERT, KEY_HOME, KEY_PAGEUP, KEY_DELETE, KEY_END,
    KEY_PAGEDOWN, KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP,
    [0x53] = KEY_NUMLOCK, KEY_KPSLASH, KEY_KPASTERISK, KEY_KPMINUS, KEY_KPPLUS, KEY_KPENTER, KEY_KP1, KEY_KP2,
    KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9, KEY_KP0, KEY_KPDOT, KEY_102ND, KEY_COMPOSE,
    KEY_POWER, KEY_KPEQUAL,
    [0x7F] = KEY_MUTE, KEY_VOLUMEUP, KEY_VOLUMEDOWN,
    [0x85] = KEY_KPCOMMA,
    [0x87] = KEY_RO,
    [0xE0] = KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA, KEY_RIGHTCTRL, KEY_RIGHTSHIFT, KEY_RIGHTALT,
    KEY_RIGHTMETA,
};

/* Key code of a usage, 0 if it isn't a key we know */
static unsigned key_code(uint32_t usage)
{
    unsigned id = usage & 0xFFFF;

    switch (usage >> 16) {
    case PAGE_KEYBOARD:
        return id < ARR_SIZE(keyboard_codes) ? keyboard_codes[id] : 0;
    case PAGE_DESKTOP:
        return id == 0x81 ? KEY_POWER : 0;
    case PAGE_CONSUMER:
        return id == 0x30 ? KEY_POWER : id == 0xE2 ? KEY_MUTE : id == 0xE9 ? KEY_VOLUMEUP :
               id == 0xEA ? KEY_VOLUMEDOWN : 0;
    default:
        return 0;
    }
}

static unsigned button_code(uint32_t usage)
{
    unsigned n = usage & 0xFFFF;

    return usage >> 16 == PAGE_BUTTONS && n >= 1 && n <= 8 ? BTN_MOUSE + n - 1 : 0;
}

/* EV_REL or EV_ABS and its code, for what moves; 0 if it isn't known */
static unsigned axis_type(const struct field *f, unsigned *code)
{
    switch (f->usage) {
    case USAGE(PAGE_DESKTOP, 0x30):
    case USAGE(PAGE_DESKTOP, 0x31):
        *code = (f->usage & 0xFFFF) - 0x30;     /* REL_X and ABS_X, REL_Y and ABS_Y */
        return f->relative ? EV_REL : EV_ABS;
    case USAGE(PAGE_DESKTOP, 0x38):
        *code = REL_WHEEL;
        return f->relative ? EV_REL : 0;
    case USAGE(PAGE_CONSUMER, 0x238):
        *code = REL_HWHEEL;
        return f->relative ? EV_REL : 0;
    default:
        return 0;
    }
}

/* ---- report descriptor ---- */

struct globals {
    uint32_t page;
    int32_t min, max;
    uint32_t size, count;
    uint8_t id;
};

struct parser {
    struct hid *hid;
    struct globals now, stack[STACK_MAX];
    int depth;
    /* Local items, up to the next main one */
    uint32_t usages[USAGES_MAX];
    unsigned nusages;
    uint32_t usage_min, usage_max;
    uint16_t out_bits;          /* of the output report with the leds */
    int have_leds;
};

static int find_report(struct hid *h, uint8_t id)
{
    for (int i = 0; i < h->nreports; i++)
        if (h->reports[i].id == id)
            return i;
    if (h->nreports == REPORTS_MAX)
        return -1;
    h->reports[h->nreports].id = id;

    return h->nreports++;
}

/* The usage of the n-th variable: the last one is good for those that remain */
static uint32_t nth_usage(const struct parser *p, unsigned n)
{
    if (p->nusages > 0)
        return p->usages[MIN(n, p->nusages - 1)];

    return MIN(p->usage_min + n, p->usage_max);
}

static int known(const struct field *f)
{
    unsigned code;

    if (f->array)
        return f->usages != NULL || f->usage >> 16 == PAGE_KEYBOARD || f->usage >> 16 == PAGE_CONSUMER ||
               f->usage >> 16 == PAGE_DESKTOP;

    return key_code(f->usage) || button_code(f->usage) || axis_type(f, &code);
}

static int add_field(struct hid *h, const struct field *f)
{
    if (!known(f) || h->nfields == FIELDS_MAX)
        return 0;
    /* Doubles whenever the number is a power of two */
    if ((h->nfields & (h->nfields - 1)) == 0) {
        struct field *bigger = krealloc(h->fields, (size_t) MAX(h->nfields * 2, 1) * sizeof(*f));

        if (bigger == NULL)
            return -ENOMEM;
        h->fields = bigger;
    }
    h->fields[h->nfields++] = *f;

    return 0;
}

static int input_item(struct parser *p, uint32_t flags)
{
    const struct globals *g = &p->now;
    struct hid *h = p->hid;
    int n = find_report(h, g->id);
    struct field f = { .size = (uint8_t) g->size, .min = g->min, .max = g->max, .relative = !!(flags & ITEM_RELATIVE) };
    struct report *r;

    if (n < 0 || g->size > 32 || g->count > REPORT_MAX * 8 ||
        h->reports[n].bits + g->size * g->count > REPORT_MAX * 8)
        return -EINVAL;
    r = &h->reports[n];
    f.report = (uint8_t) n;
    f.bit = r->bits;
    r->bits = (uint16_t) (r->bits + g->size * g->count);
    if ((flags & ITEM_CONSTANT) || g->size == 0)
        return 0;
    if (!(flags & ITEM_VARIABLE)) {
        f.array = 1;
        f.count = (uint16_t) g->count;
        f.usage = p->usage_min;
        if (p->nusages > 0) {
            size_t size = (size_t) (MAX(g->max - g->min, 0) + 1);
            uint32_t *list;

            size = MIN(size, (size_t) USAGES_MAX);
            f.max = f.min + (int32_t) size - 1;
            list = kcalloc(size, sizeof(*list));
            if (list == NULL)
                return -ENOMEM;
            for (size_t i = 0; i < size && i < p->nusages; i++)
                list[i] = p->usages[i];
            f.usages = list;
        }
        n = add_field(h, &f);
        if (n || !known(&f))
            kfree((void *) f.usages);
        return n;
    }
    for (unsigned i = 0; i < g->count && n >= 0; i++) {
        f.usage = nth_usage(p, i);
        n = add_field(h, &f);
        f.bit = (uint16_t) (f.bit + g->size);
    }

    return n < 0 ? n : 0;
}

/* Only the report with the leds matters, and only its first eight bits */
static void output_item(struct parser *p, uint32_t flags)
{
    const struct globals *g = &p->now;
    struct hid *h = p->hid;

    if (p->have_leds && h->led_report != g->id)
        return;
    if (!p->have_leds && (g->page != PAGE_LEDS || (flags & ITEM_CONSTANT)))
        return;
    if (!p->have_leds) {
        p->have_leds = 1;
        h->led_report = g->id;
        memset(h->led_bit, 0xFF, sizeof(h->led_bit));
    }
    if (g->page == PAGE_LEDS && (flags & ITEM_VARIABLE) && g->size == 1)
        for (unsigned i = 0; i < g->count && i < 8; i++) {
            uint32_t usage = nth_usage(p, i);

            /* LED_NUML, LED_CAPSL and LED_SCROLLL are in the same order */
            if (usage >= USAGE(PAGE_LEDS, 1) && usage <= USAGE(PAGE_LEDS, 3) && p->out_bits + i < 8)
                h->led_bit[usage - USAGE(PAGE_LEDS, 1)] = (uint8_t) (p->out_bits + i);
        }
    p->out_bits = (uint16_t) (p->out_bits + MIN(g->size * g->count, 1024u));
    h->led_bits = (uint8_t) MIN(p->out_bits, 64);
}

static int32_t sign_extend(uint32_t v, unsigned bits)
{
    return bits == 0 || bits >= 32 ? (int32_t) v : (int32_t) (v << (32 - bits)) >> (32 - bits);
}

static int parse(struct hid *h, const uint8_t *d, size_t len)
{
    struct parser *p = kcalloc(1, sizeof(*p));
    const uint8_t *end = d + len;
    int err = 0;

    if (p == NULL)
        return -ENOMEM;
    p->hid = h;
    while (d < end && !err) {
        unsigned size = *d & 3, item = *d & 0xFC;
        uint32_t v = 0;

        if (*d == 0xFE) {
            /* Long item: nobody has ever used one */
            d += d + 1 < end ? 3 + d[1] : 1;
            continue;
        }
        size = size == 3 ? 4 : size;
        if ((size_t) (end - d) <= size)
            break;
        for (unsigned i = 0; i < size; i++)
            v |= (uint32_t) d[1 + i] << (8 * i);
        d += 1 + size;

        switch (item) {
        /* Main */
        case 0x80:
            err = input_item(p, v);
            break;
        case 0x90:
            output_item(p, v);
            break;
        case 0xA0:      /* collection, and its end */
        case 0xC0:
        case 0xB0:      /* feature */
            break;
        /* Global */
        case 0x04:
            p->now.page = v & 0xFFFF;
            continue;
        case 0x14:
            p->now.min = sign_extend(v, 8 * size);
            continue;
        case 0x24:
            p->now.max = sign_extend(v, 8 * size);
            /* Many write 255 in a byte */
            if (p->now.min >= 0 && p->now.max < 0)
                p->now.max = (int32_t) v;
            continue;
        case 0x74:
            p->now.size = v;
            continue;
        case 0x84:
            p->now.id = (uint8_t) v;
            continue;
        case 0x94:
            p->now.count = v;
            continue;
        case 0xA4:
            if (p->depth < STACK_MAX)
                p->stack[p->depth++] = p->now;
            continue;
        case 0xB4:
            if (p->depth > 0)
                p->now = p->stack[--p->depth];
            continue;
        /* Local: a usage of four bytes has its page with it */
        case 0x08:
            if (p->nusages < USAGES_MAX)
                p->usages[p->nusages++] = size == 4 ? v : USAGE(p->now.page, v);
            continue;
        case 0x18:
            p->usage_min = size == 4 ? v : USAGE(p->now.page, v);
            continue;
        case 0x28:
            p->usage_max = size == 4 ? v : USAGE(p->now.page, v);
            continue;
        default:
            continue;
        }
        p->nusages = 0;
        p->usage_min = p->usage_max = 0;
    }
    if (!p->have_leds)
        h->led_bits = 0;
    kfree(p);

    return err;
}

/* ---- reports ---- */

static uint32_t get_bits(const uint8_t *data, unsigned bit, unsigned size)
{
    uint32_t v = 0;

    for (unsigned i = 0; i < size; i++, bit++)
        v |= (uint32_t) ((data[bit / 8] >> (bit % 8)) & 1) << i;

    return v;
}

static int32_t get_value(const struct field *f, const uint8_t *data, unsigned n)
{
    uint32_t v = get_bits(data, f->bit + n * f->size, f->size);

    return f->min < 0 ? sign_extend(v, f->size) : (int32_t) v;
}

/* Usage of an element of an array, 0 if there is nothing */
static uint32_t array_usage(const struct field *f, const uint8_t *data, unsigned n)
{
    int32_t v = get_value(f, data, n);

    if (v < f->min || v > f->max)
        return 0;

    return f->usages != NULL ? f->usages[v - f->min] : f->usage + (uint32_t) (v - f->min);
}

static int array_has(const struct field *f, const uint8_t *data, uint32_t usage)
{
    for (unsigned i = 0; i < f->count; i++)
        if (array_usage(f, data, i) == usage)
            return 1;

    return 0;
}

static void repeat(void *arg)
{
    struct hid *h = arg;

    if (h->repeat_code == 0)
        return;
    keyboard_key(h->keyboard, h->repeat_code, 1);
    timer_set(&h->repeat, REPEAT_PERIOD, repeat, h);
}

/* PS/2 keyboards repeat the last key by themselves: these leave it to us */
static void key(struct hid *h, unsigned code, int pressed)
{
    if (code == 0 || h->keyboard == NULL)
        return;
    keyboard_key(h->keyboard, code, pressed);
    if (pressed && code != KEY_CAPSLOCK && code != KEY_NUMLOCK && code != KEY_SCROLLLOCK && code != KEY_LEFTCTRL &&
        code != KEY_LEFTSHIFT && code != KEY_LEFTALT && code != KEY_LEFTMETA && code != KEY_RIGHTCTRL &&
        code != KEY_RIGHTSHIFT && code != KEY_RIGHTALT && code != KEY_RIGHTMETA) {
        h->repeat_code = code;
        timer_set(&h->repeat, REPEAT_DELAY, repeat, h);
    } else if (!pressed && code == h->repeat_code) {
        h->repeat_code = 0;
        timer_cancel(&h->repeat);
    }
}

static void array_changes(struct hid *h, const struct field *f, const uint8_t *last, const uint8_t *data)
{
    /* Too many keys at once: which ones is not known */
    if (f->usage >> 16 == PAGE_KEYBOARD && array_has(f, data, USAGE(PAGE_KEYBOARD, 1)))
        return;
    for (unsigned i = 0; i < f->count; i++) {
        uint32_t usage = array_usage(f, last, i);

        if (usage != 0 && !array_has(f, data, usage))
            key(h, key_code(usage), 0);
    }
    for (unsigned i = 0; i < f->count; i++) {
        uint32_t usage = array_usage(f, data, i);

        if (usage != 0 && !array_has(f, last, usage))
            key(h, key_code(usage), 1);
    }
}

/* Whether there is something to report in the event packet of the pointer */
static int variable_changes(struct hid *h, const struct field *f, const uint8_t *last, const uint8_t *data)
{
    int32_t value = get_value(f, data, 0), before = get_value(f, last, 0);
    unsigned type, code;

    if ((code = key_code(f->usage)) != 0) {
        if (!value != !before)
            key(h, code, value != 0);
        return 0;
    }
    if (h->pointer == NULL)
        return 0;
    if ((code = button_code(f->usage)) != 0) {
        if (!value == !before)
            return 0;
        input_key(h->pointer, code, value != 0);
        return 1;
    }
    type = axis_type(f, &code);
    if (type == 0 || (type == EV_REL ? value == 0 : value == before))
        return 0;
    input_event(h->pointer, type, code, value);

    return 1;
}

static int keyboard_rolled_over(const struct hid *h, const struct report *r, const uint8_t *data)
{
    for (int i = 0; i < h->nfields; i++) {
        const struct field *f = &h->fields[i];

        if (&h->reports[f->report] == r && f->array && f->usage >> 16 == PAGE_KEYBOARD &&
            array_has(f, data, USAGE(PAGE_KEYBOARD, 1)))
            return 1;
    }

    return 0;
}

/* data has the whole report, without its number */
static void handle_report(struct hid *h, struct report *r, const uint8_t *data)
{
    int changed = 0;

    /* What was down stays down until it is known again */
    if (keyboard_rolled_over(h, r, data))
        return;
    for (int i = 0; i < h->nfields; i++) {
        const struct field *f = &h->fields[i];

        if (&h->reports[f->report] != r)
            continue;
        if (f->array)
            array_changes(h, f, r->last, data);
        else
            changed |= variable_changes(h, f, r->last, data);
    }
    if (changed)
        input_sync(h->pointer);
    memcpy(r->last, data, (r->bits + 7u) / 8);
}

static void hid_data(struct usb_pipe *pipe, int len)
{
    struct hid *h = pipe->arg;
    size_t head = h->reports[0].id != 0, need;
    struct report *r = NULL;

    if (len < 0)
        return;
    if (h->filled + (size_t) len > REPORT_MAX) {
        h->filled = 0;
        return;
    }
    memcpy(h->incoming + h->filled, pipe->buf, (size_t) len);
    h->filled += (size_t) len;
    if (h->filled <= head)
        return;
    for (int i = 0; i < h->nreports; i++)
        if (h->reports[i].id == (head ? h->incoming[0] : 0))
            r = &h->reports[i];
    need = r != NULL ? head + (r->bits + 7u) / 8 : 0;
    /* A packet that isn't full is the last one */
    if (h->filled < need && len == pipe->mps)
        return;
    if (r != NULL && h->filled >= need)
        handle_report(h, r, h->incoming + head);
    h->filled = 0;
}

/* ---- leds ---- */

/* May be called by an interrupt handler: the thread does it */
static void set_leds(struct input_dev *input)
{
    for (struct hid *h = hids; h != NULL; h = h->next)
        if (h->keyboard == input)
            h->leds_changed = 1;
    usb_kick();
}

void hid_work(void)
{
    for (struct hid *h = hids; h != NULL; h = h->next) {
        uint8_t data[9] = { h->led_report };
        size_t len = (h->led_bits + 7u) / 8;

        if (!h->leds_changed)
            continue;
        h->leds_changed = 0;
        for (int i = 0; i < 3; i++)
            if (h->led_bit[i] < 8 && (h->keyboard->led_on & (1u << i)))
                data[1] |= (uint8_t) (1u << h->led_bit[i]);
        usb_control(h->dev, USB_CLASS | USB_INTERFACE, SET_REPORT, (uint16_t) (OUTPUT_REPORT << 8 | h->led_report),
                    h->iface, h->led_report ? data : data + 1, h->led_report ? len + 1 : len);
    }
}

/* ---- probing ---- */

/* Used when a device that says it can work with the BIOS doesn't describe itself */
static const uint8_t boot_keyboard[] = {
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, /* modifiers */
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x95, 0x05, 0x75, 0x01, 0x91, 0x02,                         /* leds */
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x05, 0x07, 0x19, 0x00, 0x29, 0xE7, 0x15, 0x00, 0x26, 0xE7, 0x00, 0x95, 0x06, 0x75, 0x08, 0x81, 0x00,
};
static const uint8_t boot_mouse[] = {
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
};

static void forget_fields(struct hid *h)
{
    for (int i = 0; i < h->nfields; i++)
        kfree((void *) h->fields[i].usages);
    kfree(h->fields);
    for (int i = 0; i < h->nreports; i++)
        kfree(h->reports[i].last);
    memset(h->reports, 0, sizeof(h->reports));
    h->fields = NULL;
    h->nfields = h->nreports = 0;
    h->led_bits = 0;
}

static int read_descriptor(struct hid *h, const struct usb_interface *iface)
{
    const uint8_t *hid = usb_find_desc(iface, DESC_HID, NULL);
    size_t len = hid != NULL && hid[0] >= 9 && hid[6] == DESC_REPORT ? (size_t) (hid[7] | hid[8] << 8) : 0;
    uint8_t *desc;
    int r;

    if (len == 0 || len > USB_CONTROL_MAX)
        return -EINVAL;
    desc = kalloc(len);
    if (desc == NULL)
        return -ENOMEM;
    r = usb_control(h->dev, USB_IN | USB_INTERFACE, USB_GET_DESCRIPTOR, DESC_REPORT << 8, iface->number, desc, len);
    if (r > 0)
        r = parse(h, desc, (size_t) r);
    else if (r == 0)
        r = -EIO;
    kfree(desc);

    return r < 0 ? r : h->nfields == 0 ? -ENOENT : 0;
}

/* The input device for the fields that say so, NULL if there are none */
static struct input_dev *make_input(struct hid *h, int keyboard)
{
    static const char *const kinds[] = { "pointer", "keyboard" };
    struct input_dev *input = kcalloc(1, sizeof(*input) + 80);
    char *name = (char *) (input + 1);
    int any = 0;

    if (input == NULL)
        return NULL;
    for (int i = 0; i < h->nfields; i++) {
        const struct field *f = &h->fields[i];
        unsigned code = 0, type = 0;

        if (keyboard) {
            /* A key of the keyboard page makes a keyboard, one alone (volume) too */
            any |= f->array || key_code(f->usage) != 0;
            continue;
        }
        if (f->array || key_code(f->usage))
            continue;
        if ((code = button_code(f->usage)) != 0) {
            input_set_bit(input->ev, EV_KEY);
            input_set_bit(input->key, code);
        } else if ((type = axis_type(f, &code)) == EV_REL) {
            input_set_bit(input->ev, EV_REL);
            input_set_bit(input->rel, code);
            any = 1;
        } else if (type == EV_ABS) {
            input_set_bit(input->ev, EV_ABS);
            input_set_bit(input->abs, code);
            input->axis[code].minimum = f->min;
            input->axis[code].maximum = f->max;
            any = 1;
        }
    }
    if (!any) {
        kfree(input);
        return NULL;
    }
    if (keyboard) {
        keyboard_describe(input);
        input->set_leds = h->led_bits > 0 ? set_leds : NULL;
    }
    input->all = keyboard ? &input_keyboard : &input_mouse;
    ksnprintf(name, 80, "%s %s", h->dev->name, kinds[keyboard]);
    input->name = name;
    input->phys = "usb";
    input->id = (struct input_id) { BUS_USB, h->dev->desc.vendor, h->dev->desc.product, h->dev->desc.version };

    return input;
}

static void hid_remove(struct usb_dev *dev, void *priv)
{
    struct hid *h = priv, **link;
    uint32_t flags;

    (void) dev;
    if (h->pipe != NULL)
        usb_pipe_close(h->pipe);
    flags = irq_save();
    timer_cancel(&h->repeat);
    /* Nothing is held anymore, and the console has to know */
    for (int i = 0; i < h->nreports; i++) {
        struct report *r = &h->reports[i];
        uint8_t *none = r->last != NULL ? kcalloc(1, (r->bits + 7u) / 8 + 1) : NULL;

        if (none != NULL)
            for (int k = 0; k < h->nfields; k++) {
                const struct field *f = &h->fields[k];

                if (f->report != i)
                    continue;
                if (f->array)
                    array_changes(h, f, r->last, none);
                else if (key_code(f->usage))
                    variable_changes(h, f, r->last, none);
            }
        kfree(none);
    }
    timer_cancel(&h->repeat);
    for (link = &hids; *link != NULL; link = &(*link)->next)
        if (*link == h) {
            *link = h->next;
            break;
        }
    irq_restore(flags);
    if (h->keyboard != NULL)
        input_unregister(h->keyboard);
    if (h->pointer != NULL)
        input_unregister(h->pointer);
    kfree(h->keyboard);
    kfree(h->pointer);
    forget_fields(h);
    kfree(h->incoming);
    kfree(h);
}

static int hid_probe(struct usb_dev *dev, const struct usb_interface *iface, void **priv)
{
    int boot = iface->subclass == SUBCLASS_BOOT;
    struct hid *h;
    int r;

    if (iface->class != USB_CLASS_HID)
        return -ENODEV;
    h = kcalloc(1, sizeof(*h));
    if (h == NULL)
        return -ENOMEM;
    h->dev = dev;
    h->iface = iface->number;
    h->incoming = kalloc(REPORT_MAX);
    r = h->incoming == NULL ? -ENOMEM : read_descriptor(h, iface);
    if (r == -ENOMEM)
        goto fail;
    if (r < 0) {
        forget_fields(h);
        if (!boot || (iface->protocol != PROTOCOL_KEYBOARD && iface->protocol != PROTOCOL_MOUSE))
            goto fail;
        if (iface->protocol == PROTOCOL_KEYBOARD)
            r = parse(h, boot_keyboard, sizeof(boot_keyboard));
        else
            r = parse(h, boot_mouse, sizeof(boot_mouse));
        if (r < 0)
            goto fail;
        r = 1;
    }
    /* 0: the reports of the BIOS, 1: those that were described */
    if (boot)
        usb_control(dev, USB_CLASS | USB_INTERFACE, SET_PROTOCOL, r == 0, iface->number, NULL, 0);
    /* Only when something changes. It is optional for all but keyboards */
    usb_control(dev, USB_CLASS | USB_INTERFACE, SET_IDLE, 0, iface->number, NULL, 0);

    r = -ENOMEM;
    for (int i = 0; i < h->nreports; i++) {
        h->reports[i].last = kcalloc(1, (h->reports[i].bits + 7u) / 8 + 1);
        if (h->reports[i].last == NULL)
            goto fail;
    }
    h->keyboard = make_input(h, 1);
    h->pointer = make_input(h, 0);
    r = -ENODEV;
    if (h->keyboard == NULL && h->pointer == NULL)
        goto fail;
    h->next = hids;
    hids = h;
    if ((h->keyboard != NULL && input_register(h->keyboard)) || (h->pointer != NULL && input_register(h->pointer))) {
        hid_remove(dev, h);
        return -ENOSPC;
    }
    h->pipe = usb_pipe_open(dev, iface, hid_data, h);
    if (h->pipe == NULL) {
        hid_remove(dev, h);
        return -EIO;
    }
    *priv = h;

    return 0;
fail:
    kfree(h->keyboard);
    kfree(h->pointer);
    forget_fields(h);
    kfree(h->incoming);
    kfree(h);
    return r;
}

const struct usb_driver hid_driver = { "hid", hid_probe, hid_remove };
