#include <drivers/usb/usb.h>
#include <include/asm.h>
#include <arch/cpu.h>
#include <arch/idt.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/vmm.h>
#include <proc/sched.h>
#include <proc/timer.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define PCI_SERIAL_BUS      0x0C
#define PCI_USB             0x03

#define ADDRESS_MAX         127
#define TRIES               3
#define POLL_MS             250     /* controllers with poll_ports */

static const struct usb_driver *const drivers[] = { &hub_driver, &hid_driver, &storage_driver };

static struct usb_hc *controllers;
static struct usb_pipe *pipes;
static struct wait_queue work_wait;
static volatile int work;
/* Data of the control transfers: the kernel stack may cross a page */
static uint8_t *control_buf;

void usb_kick(void)
{
    work = 1;
    wake_up(&work_wait);
}

void usb_msleep(unsigned ms)
{
    /* The first tick may be about to come */
    sleep_on(NULL, (ms * BUTOS_HZ + 999) / 1000 + 1);
}

/* ---- for the controllers ---- */

void usb_pause(unsigned ms, int polled)
{
    if (!polled)
        usb_msleep(ms);
    else
        for (uint32_t us = ms * 1000; us > 0; us--)
            io_delay();
}

int usb_wait(struct usb_hc *hc, volatile int *done, unsigned ms, int polled)
{
    uint32_t flags, end;

    if (polled) {
        /* The clock may be stopped, with the interrupts. A delay and a look at the controller take
           a microsecond, or a few */
        for (uint32_t us = ms * 1000; !*done && us > 0; us--) {
            flags = irq_save();
            hc->ops->irq(hc);
            irq_restore(flags);
            if (!*done)
                io_delay();
        }
        return *done ? 0 : -ETIMEDOUT;
    }
    flags = irq_save();
    end = ticks + (ms * BUTOS_HZ + 999) / 1000 + 1;
    while (!*done && (int32_t) (end - ticks) > 0)
        sleep_on(&hc->wait, end - ticks);
    irq_restore(flags);

    return *done ? 0 : -ETIMEDOUT;
}

unsigned usb_interval(const struct usb_pipe *pipe, unsigned max)
{
    unsigned ms, n = 1;

    /* High speed counts in powers of two of 125 us, the others in milliseconds */
    if (pipe->dev->speed >= USB_HIGH)
        ms = pipe->interval < 4 ? 1 : 1u << (MIN(pipe->interval, 16) - 4);
    else
        ms = MAX(pipe->interval, 1);
    while (n * 2 <= ms && n * 2 <= max)
        n *= 2;

    return n;
}

int usb_pipe_done(struct usb_pipe *pipe, int len)
{
    if (pipe->dev->gone)
        return 0;
    if (len >= 0) {
        pipe->errors = pipe->restarts = 0;
        pipe->done(pipe, len);
        return 1;
    }
    if (len == -EPIPE && pipe->restarts < TRIES) {
        pipe->halted = 1;
        usb_kick();
        return 0;
    }
    /* Interference goes away; if it doesn't, the device was probably unplugged */
    if (len != -EPIPE && ++pipe->errors < 50)
        return 1;
    pipe->done(pipe, -ENODEV);

    return 0;
}

static void restart_pipes(void)
{
    for (struct usb_pipe *pipe = pipes; pipe != NULL; pipe = pipe->next) {
        if (!pipe->halted || pipe->dev->gone)
            continue;
        pipe->halted = 0;
        pipe->restarts++;
        pipe->dev->hc->ops->pipe_close(pipe);
        usb_control(pipe->dev, USB_ENDPOINT, USB_CLEAR_FEATURE, 0, pipe->endpoint | USB_IN, NULL, 0);
        pipe->open = !pipe->dev->hc->ops->pipe_open(pipe);
    }
}

volatile uint8_t *usb_map(const struct pci_func *f, size_t size)
{
    uint32_t bar = pci_func_read(f, BAR0_OFFSET);

    /* In I/O space, or 64 bits wide and above 4 GiB */
    if ((bar & 1) || (bar & ~0xFu) == 0 || ((bar & 6) == 4 && pci_func_read(f, BAR1_OFFSET) != 0))
        return NULL;

    return vmm_map_mmio(bar & ~0xFu, size);
}

static void usb_irq(struct trapframe *tf)
{
    (void) tf;
    for (struct usb_hc *hc = controllers; hc != NULL; hc = hc->next)
        if (hc->irq != 0)
            hc->ops->irq(hc);
}

/* For controllers without an interrupt line, and those whose interrupts don't get here: on some
   boards the line the BIOS wrote is only right for who doesn't use the old interrupt controller */
static void tick(void *arg)
{
    static struct timer timer;

    (void) arg;
    for (struct usb_hc *hc = controllers; hc != NULL; hc = hc->next)
        hc->ops->irq(hc);
    timer_set(&timer, 1, tick, NULL);
}

void usb_register(struct usb_hc *hc)
{
    static int count, ticking;
    struct usb_hc **link;
    uint32_t line = pci_func_read(&hc->pci, INT_LINE_OFFSET);

    hc->number = ++count;
    hc->irq = (line & 0xFF) < IRQ_NUM && (line & 0xFF00) != 0 ? (int) (line & 0xFF) : 0;
    hc->nports = MIN(hc->nports, USB_PORTS_MAX);
    for (link = &controllers; *link != NULL; link = &(*link)->next)
        ;
    *link = hc;
    printk("usb%d: %s controller, %d ports, ", hc->number, hc->ops->name, hc->nports);
    if (hc->irq != 0) {
        printk("IRQ %d\n", hc->irq);
        irq_set_handler(hc->irq, usb_irq);
    } else {
        printk("no IRQ\n");
    }
    if (!ticking)
        tick(NULL);
    ticking = 1;
}

/* ---- requests and descriptors ---- */

int usb_control(struct usb_dev *dev, uint8_t type, uint8_t request, uint16_t value, uint16_t index, void *buf,
                size_t len)
{
    struct usb_request req = { type, request, value, index, (uint16_t) len };
    int r;

    if (dev->gone)
        return -ENODEV;
    if (len > USB_CONTROL_MAX)
        return -EINVAL;
    if (!(type & USB_IN) && len > 0)
        memcpy(control_buf, buf, len);
    r = dev->hc->ops->control(dev, &req, control_buf, 0);
    if ((type & USB_IN) && r > 0)
        memcpy(buf, control_buf, (size_t) r);

    return r;
}

int usb_control_polled(struct usb_dev *dev, uint8_t type, uint8_t request, uint16_t value, uint16_t index)
{
    struct usb_request req = { type, request, value, index, 0 };

    return dev->gone ? -ENODEV : dev->hc->ops->control(dev, &req, NULL, 1);
}

static int get_descriptor(struct usb_dev *dev, uint8_t type, uint8_t n, uint16_t lang, void *buf, size_t len)
{
    return usb_control(dev, USB_IN, USB_GET_DESCRIPTOR, (uint16_t) (type << 8 | n), lang, buf, len);
}

/* A string of the device in ASCII, "" if there is none. out has the size of its name */
static void read_string(struct usb_dev *dev, uint8_t n, char *out)
{
    uint8_t s[128];
    size_t at = 0;
    int len;

    out[0] = '\0';
    len = n == 0 ? 0 : get_descriptor(dev, USB_DESC_STRING, n, 0x0409, s, sizeof(s));
    if (len < 2 || s[1] != USB_DESC_STRING)
        return;
    len = MIN(len, s[0]);
    for (int i = 2; i + 1 < len && at + 1 < sizeof(dev->name); i += 2)
        out[at++] = s[i + 1] == 0 && s[i] >= ' ' && s[i] < 0x7F ? (char) s[i] : '?';
    while (at > 0 && out[at - 1] == ' ')
        at--;
    out[at] = '\0';
}

const uint8_t *usb_find_desc(const struct usb_interface *iface, uint8_t type, const uint8_t *prev)
{
    const uint8_t *p = prev == NULL ? iface->desc : prev + prev[0], *end = iface->desc + iface->len;

    for (; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0])
        if (p[1] == type)
            return p;

    return NULL;
}

struct usb_pipe *usb_pipe_open(struct usb_dev *dev, const struct usb_interface *iface,
                               void (*done)(struct usb_pipe *, int len), void *arg)
{
    const struct usb_endpoint_desc *ep = NULL;
    const uint8_t *p = NULL;
    struct usb_pipe *pipe;
    size_t size = 16;

    while (ep == NULL && (p = usb_find_desc(iface, USB_DESC_ENDPOINT, p)) != NULL)
        if (p[0] >= sizeof(*ep) && (p[2] & USB_IN) && (p[3] & 3) == 3)
            ep = (const struct usb_endpoint_desc *) p;
    if (ep == NULL)
        return NULL;
    pipe = kcalloc(1, sizeof(*pipe));
    if (pipe == NULL)
        return NULL;
    pipe->dev = dev;
    pipe->endpoint = ep->address & 0x0F;
    pipe->interval = ep->interval;
    pipe->mps = ep->mps & 0x7FF;
    pipe->done = done;
    pipe->arg = arg;
    /* A block aligned to its size, a power of two, doesn't cross a page */
    while (size < pipe->mps)
        size *= 2;
    pipe->buf = aligned_kalloc(size, size);
    if (pipe->mps == 0 || pipe->mps > 1024 || pipe->buf == NULL || dev->hc->ops->pipe_open(pipe)) {
        kfree(pipe->buf);
        kfree(pipe);
        return NULL;
    }
    pipe->open = 1;
    pipe->next = pipes;
    pipes = pipe;

    return pipe;
}

void usb_pipe_close(struct usb_pipe *pipe)
{
    struct usb_pipe **link;

    for (link = &pipes; *link != pipe; link = &(*link)->next)
        ;
    *link = pipe->next;
    if (pipe->open)
        pipe->dev->hc->ops->pipe_close(pipe);
    kfree(pipe->buf);
    kfree(pipe);
}

int usb_bulk_open(struct usb_dev *dev, const struct usb_interface *iface, uint8_t direction, struct usb_bulk *bulk)
{
    const uint8_t *p = NULL;

    while ((p = usb_find_desc(iface, USB_DESC_ENDPOINT, p)) != NULL) {
        const struct usb_endpoint_desc *ep = (const struct usb_endpoint_desc *) p;
        const uint8_t *next = p + p[0];

        if (p[0] < 7 || (ep->address & USB_IN) != direction || (ep->attributes & 3) != 2)
            continue;
        memset(bulk, 0, sizeof(*bulk));
        bulk->dev = dev;
        bulk->address = ep->address;
        bulk->mps = ep->mps & 0x7FF;
        if (dev->speed == USB_SUPER && next + 3 <= iface->desc + iface->len && next[1] == USB_DESC_COMPANION)
            bulk->burst = MIN(next[2], 15);
        if (bulk->mps == 0 || bulk->mps > 1024 || dev->hc->ops->bulk == NULL)
            return -EINVAL;
        return dev->hc->ops->bulk_open != NULL ? dev->hc->ops->bulk_open(bulk) : 0;
    }

    return -ENODEV;
}

int usb_bulk(struct usb_bulk *bulk, void *buf, size_t len, unsigned ms)
{
    if (len == 0 || len > USB_BULK_MAX)
        return -EINVAL;

    return bulk->dev->gone ? -ENODEV : bulk->dev->hc->ops->bulk(bulk, buf, len, ms);
}

int usb_bulk_clear(struct usb_bulk *bulk)
{
    struct usb_dev *dev = bulk->dev;
    int r = usb_control_polled(dev, USB_ENDPOINT, USB_CLEAR_FEATURE, 0, bulk->address);

    bulk->toggle = 0;
    if (r >= 0 && dev->hc->ops->bulk_reset != NULL)
        r = dev->hc->ops->bulk_reset(bulk);

    return r < 0 ? r : 0;
}

/* ---- devices ---- */

static uint8_t new_address(struct usb_hc *hc)
{
    for (unsigned a = 1; a <= ADDRESS_MAX; a++)
        if (!(hc->addresses[a / 32] & (1u << (a % 32)))) {
            hc->addresses[a / 32] |= 1u << (a % 32);
            return (uint8_t) a;
        }

    return 0;
}

/* From the default address to its own, with what is needed to talk to it */
static int set_address(struct usb_dev *dev)
{
    struct usb_hc *hc = dev->hc;
    uint8_t address;
    int r;

    dev->mps0 = dev->speed == USB_SUPER ? 512 : dev->speed == USB_HIGH ? 64 : 8;
    if (hc->ops->set_address != NULL) {
        r = hc->ops->set_address(dev);
        if (r)
            return r;
        usb_msleep(10);
    }
    /* The size of the packets of endpoint 0 is in the first eight bytes, which take one packet anyway */
    r = get_descriptor(dev, USB_DESC_DEVICE, 0, 0, &dev->desc, 8);
    if (r < 8)
        return r < 0 ? r : -EIO;
    if (dev->speed == USB_FULL && dev->desc.mps0 != dev->mps0) {
        if (dev->desc.mps0 != 16 && dev->desc.mps0 != 32 && dev->desc.mps0 != 64)
            return -EIO;
        dev->mps0 = dev->desc.mps0;
        if (hc->ops->set_mps0 != NULL)
            r = hc->ops->set_mps0(dev);
        if (r < 0)
            return r;
    }
    if (hc->ops->set_address == NULL) {
        address = new_address(hc);
        if (address == 0)
            return -ENOSPC;
        r = usb_control(dev, 0, USB_SET_ADDRESS, address, 0, NULL, 0);
        dev->address = address;
        if (r < 0)
            return r;
        usb_msleep(10);
    }
    r = get_descriptor(dev, USB_DESC_DEVICE, 0, 0, &dev->desc, sizeof(dev->desc));

    return r < 0 ? r : r < (int) sizeof(dev->desc) ? -EIO : 0;
}

static int read_config(struct usb_dev *dev)
{
    uint8_t head[9];
    size_t len;
    int r = get_descriptor(dev, USB_DESC_CONFIG, 0, 0, head, sizeof(head));

    if (r < (int) sizeof(head))
        return r < 0 ? r : -EIO;
    len = MIN((size_t) (head[2] | head[3] << 8), (size_t) USB_CONTROL_MAX);
    if (len < sizeof(head))
        return -EIO;
    dev->config = kalloc(len);
    if (dev->config == NULL)
        return -ENOMEM;
    r = get_descriptor(dev, USB_DESC_CONFIG, 0, 0, dev->config, len);
    if (r < (int) sizeof(head))
        return r < 0 ? r : -EIO;
    dev->config_len = (size_t) r;

    return usb_control(dev, 0, USB_SET_CONFIG, dev->config[5], 0, NULL, 0);
}

/* Offers every interface (its first alternate setting, which is the current one) to the drivers */
static void bind_drivers(struct usb_dev *dev)
{
    const uint8_t *p = dev->config, *end = p + dev->config_len;
    struct usb_interface iface;

    while (p + 2 <= end && p[0] >= 2 && p + p[0] <= end) {
        const uint8_t *d = p;

        p += p[0];
        if (d[1] != USB_DESC_INTERFACE || d[0] < 9)
            continue;
        iface.number = d[2];
        iface.alternate = d[3];
        iface.class = d[5];
        iface.subclass = d[6];
        iface.protocol = d[7];
        iface.desc = p;
        while (p + 2 <= end && p[0] >= 2 && p + p[0] <= end && p[1] != USB_DESC_INTERFACE)
            p += p[0];
        iface.len = (size_t) (p - iface.desc);
        if (iface.alternate != 0)
            continue;
        for (size_t i = 0; i < ARR_SIZE(drivers) && dev->nifaces < USB_IFACES_MAX; i++)
            if (drivers[i]->probe(dev, &iface, &dev->ifaces[dev->nifaces].priv) == 0) {
                dev->ifaces[dev->nifaces++].driver = drivers[i];
                break;
            }
    }
}

static void free_dev(struct usb_dev *dev)
{
    struct usb_hc *hc = dev->hc;

    if (hc->ops->release != NULL)
        hc->ops->release(dev);
    if (dev->address != 0)
        hc->addresses[dev->address / 32] &= ~(1u << (dev->address % 32));
    kfree(dev->config);
    kfree(dev);
}

void usb_remove(struct usb_dev *dev)
{
    /* So that the drivers don't wait for answers */
    dev->gone = 1;
    while (dev->nifaces > 0) {
        dev->nifaces--;
        dev->ifaces[dev->nifaces].driver->remove(dev, dev->ifaces[dev->nifaces].priv);
    }
    printk("usb%d: %s unplugged\n", dev->hc->number, dev->name);
    free_dev(dev);
}

/* The device that has just been reset on a port */
static int add_dev(struct usb_hc *hc, struct usb_dev *hub, int port, enum usb_speed speed, struct usb_dev **slot)
{
    static const char *const speeds[] = { "low", "full", "high", "super" };
    struct usb_dev *dev = kcalloc(1, sizeof(*dev));
    int r;

    if (dev == NULL)
        return -ENOMEM;
    dev->hc = hc;
    dev->hub = hub;
    dev->port = (uint8_t) port;
    dev->speed = speed;
    dev->root_port = hub != NULL ? hub->root_port : dev->port;
    if (hub != NULL) {
        dev->depth = (uint8_t) (hub->depth + 1);
        dev->route = hub->route | (uint32_t) port << (4 * hub->depth);
        if (speed < USB_HIGH) {
            dev->tt_hub = hub->speed == USB_HIGH ? hub : hub->tt_hub;
            dev->tt_port = hub->speed == USB_HIGH ? dev->port : hub->tt_port;
        }
    }
    r = set_address(dev);
    if (r == 0) {
        char maker[sizeof(dev->name)];

        read_string(dev, dev->desc.manufacturer_str, maker);
        read_string(dev, dev->desc.product_str, dev->name);
        /* Some products repeat who made them */
        if (maker[0] != '\0' && strncmp(maker, dev->name, strlen(maker))) {
            size_t n = strlen(maker);

            if (dev->name[0] != '\0' && n + 1 < sizeof(maker)) {
                maker[n++] = ' ';
                strncpy(maker + n, dev->name, sizeof(maker) - n - 1);
                maker[sizeof(maker) - 1] = '\0';
            }
            memcpy(dev->name, maker, sizeof(maker));
        }
        if (dev->name[0] == '\0')
            ksnprintf(dev->name, sizeof(dev->name), "device %04x:%04x", dev->desc.vendor, dev->desc.product);
        r = read_config(dev);
    }
    if (r < 0) {
        free_dev(dev);
        return r;
    }
    printk("usb%d: %s, %s speed\n", hc->number, dev->name, speeds[speed]);
    *slot = dev;
    bind_drivers(dev);

    return 0;
}

static int hub_port_reset(struct usb_dev *hub, int port);
static int still_there(struct usb_hc *hc, struct usb_dev *hub, int port);

void usb_port_event(struct usb_hc *hc, struct usb_dev *hub, int port, int status, struct usb_dev **slot)
{
    int r = 0;

    if (*slot != NULL && ((status & PORT_CHANGED) || !(status & PORT_CONNECTED))) {
        struct usb_dev *dev = *slot;

        *slot = NULL;
        usb_remove(dev);
    }
    if (*slot != NULL || !(status & PORT_CONNECTED) || !(status & PORT_CHANGED))
        return;
    /* The contacts bounce, and the device has to start */
    usb_msleep(100);
    for (int i = 0; i < TRIES && still_there(hc, hub, port); i++) {
        r = hub != NULL ? hub_port_reset(hub, port) : hc->ops->port_reset(hc, port);
        if (r == -ENODEV)
            return;
        if (r >= 0) {
            usb_msleep(10);
            r = add_dev(hc, hub, port, (enum usb_speed) r, slot);
        }
        if (r >= 0)
            return;
        usb_msleep(100);
    }
    if (r < 0)
        printk("usb%d: the device on port %d doesn't work (error %d)\n", hc->number, port, -r);
}

/* ---- hubs ---- */

#define HUB_DESC            0x29
#define PORT_RESET          4       /* features */
#define PORT_POWER          8
#define C_PORT_CONNECTION   16
#define C_PORT_RESET        20

#define STATUS_CONNECTION   BIT(0)
#define STATUS_ENABLE       BIT(1)
#define STATUS_LOW_SPEED    BIT(9)
#define STATUS_HIGH_SPEED   BIT(10)
#define CHANGE_CONNECTION   BIT(16)
#define CHANGE_RESET        BIT(20)

struct hub {
    struct usb_dev *dev;
    struct hub *next;
    struct usb_pipe *pipe;
    volatile int changed;       /* the thread has to look at its ports */
    struct usb_dev *children[USB_HUB_PORTS_MAX];
};

static struct hub *hubs;

static int port_status(struct usb_dev *hub, int port, uint32_t *status)
{
    int r = usb_control(hub, USB_IN | USB_CLASS | USB_OTHER, USB_GET_STATUS, 0, (uint16_t) port, status, 4);

    return r < 0 ? r : r < 4 ? -EIO : 0;
}

static int port_feature(struct usb_dev *hub, int port, int set, int feature)
{
    return usb_control(hub, USB_CLASS | USB_OTHER, set ? USB_SET_FEATURE : USB_CLEAR_FEATURE, (uint16_t) feature,
                       (uint16_t) port, NULL, 0);
}

static int hub_port_reset(struct usb_dev *hub, int port)
{
    uint32_t status = 0;
    int r = port_feature(hub, port, 1, PORT_RESET);

    for (int i = 0; r >= 0 && i < 25; i++) {
        usb_msleep(20);
        r = port_status(hub, port, &status);
        if (r >= 0 && (status & CHANGE_RESET)) {
            port_feature(hub, port, 0, C_PORT_RESET);
            if (!(status & STATUS_CONNECTION) || !(status & STATUS_ENABLE))
                return -EIO;
            return status & STATUS_LOW_SPEED ? USB_LOW : status & STATUS_HIGH_SPEED ? USB_HIGH : USB_FULL;
        }
    }

    return r < 0 ? r : -ETIMEDOUT;
}

/* The device didn't go away during the pause */
static int still_there(struct usb_hc *hc, struct usb_dev *hub, int port)
{
    uint32_t status;

    if (hub == NULL)
        return hc->ops->port_status(hc, port) & PORT_CONNECTED;

    return port_status(hub, port, &status) == 0 && (status & STATUS_CONNECTION);
}

static void hub_changed(struct usb_pipe *pipe, int len)
{
    struct hub *h = pipe->arg;

    if (len < 0)
        return;
    h->changed = 1;
    usb_kick();
}

static int hub_probe(struct usb_dev *dev, const struct usb_interface *iface, void **priv)
{
    uint8_t desc[9] = { 0 };
    struct hub *h;
    int r;

    /* The high speed half of a USB 3 hub is a hub of its own, and takes every device that isn't faster */
    if (iface->class != USB_CLASS_HUB || dev->speed == USB_SUPER)
        return -ENODEV;
    if (dev->depth >= USB_DEPTH_MAX - 1) {
        printk("usb%d: too many hubs one after the other\n", dev->hc->number);
        return -ENODEV;
    }
    r = usb_control(dev, USB_IN | USB_CLASS, USB_GET_DESCRIPTOR, HUB_DESC << 8, 0, desc, sizeof(desc));
    if (r < 7)
        return -EIO;
    h = kcalloc(1, sizeof(*h));
    if (h == NULL)
        return -ENOMEM;
    h->dev = dev;
    dev->nports = MIN(desc[2], USB_HUB_PORTS_MAX);
    dev->children = h->children;
    if (dev->hc->ops->set_hub != NULL && dev->hc->ops->set_hub(dev, dev->nports, (desc[3] >> 5) & 3)) {
        kfree(h);
        return -EIO;
    }
    for (int port = 1; port <= dev->nports; port++)
        port_feature(dev, port, 1, PORT_POWER);
    usb_msleep(2u * desc[5] + 20);
    h->pipe = usb_pipe_open(dev, iface, hub_changed, h);
    if (h->pipe == NULL) {
        dev->nports = 0;
        kfree(h);
        return -EIO;
    }
    /* Whatever is already plugged in */
    h->changed = 1;
    h->next = hubs;
    hubs = h;
    usb_kick();
    *priv = h;

    return 0;
}

static void hub_remove(struct usb_dev *dev, void *priv)
{
    struct hub *h = priv, **link;

    for (int i = 0; i < dev->nports; i++)
        if (h->children[i] != NULL) {
            struct usb_dev *child = h->children[i];

            h->children[i] = NULL;
            usb_remove(child);
        }
    dev->nports = 0;
    usb_pipe_close(h->pipe);
    for (link = &hubs; *link != h; link = &(*link)->next)
        ;
    *link = h->next;
    kfree(h);
}

const struct usb_driver hub_driver = { "hub", hub_probe, hub_remove };

static void scan_ports(struct hub *h)
{
    struct usb_dev *dev = h->dev;

    for (int port = 1; port <= dev->nports; port++) {
        uint32_t status;
        int event;

        if (port_status(dev, port, &status))
            continue;
        event = status & STATUS_CONNECTION ? PORT_CONNECTED : 0;
        if ((status & CHANGE_CONNECTION) || (event && h->children[port - 1] == NULL))
            event |= PORT_CHANGED;
        /* All the changes: the hub goes on telling as long as there is one */
        for (int i = 0; i < 5; i++)
            if (status & (1u << (16 + i)))
                port_feature(dev, port, 0, C_PORT_CONNECTION + i);
        usb_port_event(dev->hc, dev, port, event, &h->children[port - 1]);
    }
}

void hub_work(void)
{
    struct hub *h;

    /* From the beginning after each one: anything may have been plugged in or out meanwhile */
    do {
        for (h = hubs; h != NULL && !h->changed; h = h->next)
            ;
        if (h != NULL) {
            h->changed = 0;
            scan_ports(h);
        }
    } while (h != NULL);
}

/* ---- the thread ---- */

static void usb_thread(void *arg)
{
    int poll = 0, first = 1;

    (void) arg;
    for (struct usb_hc *hc = controllers; hc != NULL; hc = hc->next)
        poll |= hc->poll_ports;
    for (;;) {
        uint32_t flags;

        work = 0;
        for (struct usb_hc *hc = controllers; hc != NULL; hc = hc->next)
            for (int port = 1; port <= hc->nports; port++)
                usb_port_event(hc, NULL, port, hc->ops->port_status(hc, port) | (first ? PORT_CHANGED : 0),
                               &hc->devs[port - 1]);
        first = 0;
        restart_pipes();
        hub_work();
        hid_work();
        flags = irq_save();
        if (!work)
            sleep_on(&work_wait, poll ? POLL_MS * BUTOS_HZ / 1000 : 0);
        irq_restore(flags);
    }
}

static void walk(struct usb_dev *dev, void (*fn)(struct usb_dev *, void *), void *arg)
{
    if (dev == NULL)
        return;
    fn(dev, arg);
    for (int i = 0; i < dev->nports; i++)
        walk(dev->children[i], fn, arg);
}

int usb_present(void)
{
    return controllers != NULL;
}

void usb_for_each(void (*fn)(struct usb_dev *, void *), void *arg)
{
    for (struct usb_hc *hc = controllers; hc != NULL; hc = hc->next)
        for (int i = 0; i < hc->nports; i++)
            walk(hc->devs[i], fn, arg);
}

/* Those with the most to say first: the ports of an EHCI go to its companions when it gives them up */
static void attach(const struct pci_func *f, void *arg)
{
    static void (*const attach_fns[])(const struct pci_func *) = {
        [0x00] = uhci_attach, [0x10] = ohci_attach, [0x20] = ehci_attach, [0x30] = xhci_attach,
    };
    uint8_t wanted = *(const uint8_t *) arg;

    if (f->prog_if == wanted)
        attach_fns[wanted](f);
}

void usb_init(void)
{
    static uint8_t kinds[] = { 0x30, 0x20, 0x10, 0x00 };

    control_buf = aligned_kalloc(USB_CONTROL_MAX, USB_CONTROL_MAX);
    if (control_buf == NULL)
        return;
    for (size_t i = 0; i < ARR_SIZE(kinds); i++)
        pci_find_class(PCI_SERIAL_BUS, PCI_USB, attach, &kinds[i]);
    if (controllers != NULL)
        kthread_create("usb", usb_thread, NULL);
}
