/*
 * xHCI: the controller of USB 3, which takes care of every speed. We leave
 * work (struct trb) in rings, one for each endpoint and one for the commands to
 * the controller itself, and it writes in another ring what became of it. It
 * assigns addresses and keeps the state of devices and endpoints ("contexts").
 */
#include <drivers/usb/usb.h>
#include <include/asm.h>
#include <arch/cpu.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <proc/sched.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define MMIO_SIZE           0x10000

/* Capability registers */
#define HCSPARAMS1          0x04
#define HCSPARAMS2          0x08
#define HCCPARAMS1          0x10
#define DBOFF               0x14
#define RTSOFF              0x18
#define HCS1_SLOTS(v)       ((v) & 0xFF)
#define HCS1_PORTS(v)       ((v) >> 24)
#define HCS2_SCRATCHPADS(v) ((((v) >> 21) & 0x1F) << 5 | ((v) >> 27))
#define HCC1_CSZ            BIT(2)          /* contexts of 64 bytes */
#define HCC1_XECP(v)        (((v) >> 16) * 4)

/* Operational registers */
#define USBCMD              0x00
#define USBSTS              0x04
#define PAGESIZE            0x08
#define DNCTRL              0x14
#define CRCR                0x18
#define DCBAAP              0x30
#define CONFIG              0x38
#define PORTSC              0x400

#define CMD_RUN             BIT(0)
#define CMD_HCRST           BIT(1)
#define CMD_INTE            BIT(2)
#define STS_HCH             BIT(0)
#define STS_HSE             BIT(2)
#define STS_EINT            BIT(3)
#define STS_PCD             BIT(4)
#define STS_CNR             BIT(11)

#define PORT_CCS            BIT(0)
#define PORT_PED            BIT(1)          /* writing 1 disables */
#define PORT_PR             BIT(4)
#define PORT_PP             BIT(9)
#define PORT_SPEED(v)       (((v) >> 10) & 0xF)
#define PORT_CSC            BIT(17)
#define PORT_PRC            BIT(21)
#define PORT_CHANGES        (0x7Fu << 17)   /* cleared by writing 1 */
#define PORT_WPR            0x80000000u
/* What has to be written back as it was */
#define PORT_KEEP           (PORT_PP | (3u << 14) | (7u << 25))

/* Runtime registers of the first interrupter */
#define IMAN                0x20
#define IMOD                0x24
#define ERSTSZ              0x28
#define ERSTBA              0x30
#define ERDP                0x38
#define IMAN_IP             BIT(0)
#define IMAN_IE             BIT(1)
#define ERDP_BUSY           BIT(3)

/* Extended capabilities */
#define XCAP_LEGACY         1
#define LEGACY_BIOS         BIT(16)
#define LEGACY_OS           BIT(24)

struct trb {
    volatile uint32_t low, high;
    volatile uint32_t status;
    volatile uint32_t control;
};

#define TRB_CYCLE           BIT(0)
#define TRB_TOGGLE          BIT(1)          /* of a link */
#define TRB_ISP             BIT(2)          /* an event for short packets too */
#define TRB_CHAIN           BIT(4)          /* the next one is of the same transfer */
#define TRB_IOC             BIT(5)
#define TRB_IDT             BIT(6)          /* the data is in the TRB */
#define TRB_TYPE(t)         ((uint32_t) (t) << 10)
#define TRB_GET_TYPE(c)     (((c) >> 10) & 0x3F)
#define TRB_DIR_IN          BIT(16)

enum {
    TRB_NORMAL = 1, TRB_SETUP, TRB_DATA, TRB_STATUS, TRB_LINK = 6,
    TRB_ENABLE_SLOT = 9, TRB_DISABLE_SLOT, TRB_ADDRESS, TRB_CONFIGURE, TRB_EVALUATE, TRB_RESET_EP, TRB_STOP_EP,
    TRB_SET_DEQUEUE,
    TRB_EV_TRANSFER = 32, TRB_EV_COMMAND, TRB_EV_PORT,
};

/* Completion codes */
#define CC_SUCCESS          1
#define CC_STALL            6
#define CC_SHORT            13
#define CC_STOPPED          26
#define CC_STOPPED_LENGTH   27

#define RING_TRBS           (PAGE_SIZE / sizeof(struct trb))

struct ring {
    struct trb *trbs;           /* a page; the last one is a link to the first */
    unsigned at;
    uint32_t cycle;
};

struct erst_entry {
    uint32_t low, high, size, reserved;
};

#define ENDPOINTS           31              /* by number * 2 + 1 if IN; 1 is endpoint 0 */
#define EP0                 1
#define BULK_TRBS           4               /* none crosses 64 KiB */

/* Of a device */
struct xdev {
    int slot;
    void *context;                          /* written by the controller */
    void *input;                            /* what we ask it to change */
    struct ring rings[ENDPOINTS + 1];
    struct usb_pipe *pipes[ENDPOINTS + 1];
    int last_ep;
    uint32_t slot_flags[4];
};

struct xhci {
    struct usb_hc hc;
    volatile uint8_t *caps, *regs, *runtime;
    volatile uint32_t *doorbells;
    size_t context_size;
    uint32_t *dcbaa;                        /* 64 bit pointers to the contexts of the devices */
    struct ring commands, events;
    struct erst_entry *erst;
    struct xdev **slots;
    int nslots;

    /* Under way: of the thread, and polled */
    struct {
        volatile int done;
        uint32_t trb;                       /* its address, 0: none */
        uint32_t code, slot;
    } commands_out[2];
    struct {
        volatile int done;
        int slot;                           /* 0: none */
        uint32_t data;                      /* address of the TRB with the data, 0 if there is none */
        uint32_t code, left;
    } controls[2];
    struct {
        volatile int done;
        int slot, ep;                       /* 0: none */
        int n;
        uint32_t trbs[BULK_TRBS];
        size_t lengths[BULK_TRBS];
        uint32_t code;
        size_t transferred;
    } bulk;
};

#define XHCI(HC)            ((struct xhci *) (HC))

static uint32_t rd(volatile uint8_t *base, unsigned reg)
{
    return *(volatile uint32_t *) (base + reg);
}

static void wr(volatile uint8_t *base, unsigned reg, uint32_t v)
{
    *(volatile uint32_t *) (base + reg) = v;
}

static void wr64(volatile uint8_t *base, unsigned reg, uint32_t low)
{
    wr(base, reg, low);
    wr(base, reg + 4, 0);
}

/* ---- rings ---- */

static int ring_alloc(struct ring *r)
{
    uintptr_t frame = pmm_alloc_zero();

    if (frame == 0)
        return -ENOMEM;
    r->trbs = phys_to_virt(frame);
    r->at = 0;
    r->cycle = 1;

    return 0;
}

static void ring_free(struct ring *r)
{
    if (r->trbs != NULL)
        pmm_free(virt_to_phys(r->trbs));
    r->trbs = NULL;
}

/* Returns the physical address of the TRB */
static uint32_t ring_put(struct ring *r, uint32_t low, uint32_t high, uint32_t status, uint32_t control)
{
    struct trb *t = &r->trbs[r->at];
    uint32_t address = virt_to_phys(t);

    t->low = low;
    t->high = high;
    t->status = status;
    /* The cycle bit gives it to the controller */
    t->control = control | r->cycle;
    if (++r->at == RING_TRBS - 1) {
        t = &r->trbs[r->at];
        t->low = virt_to_phys(r->trbs);
        t->high = t->status = 0;
        t->control = TRB_TYPE(TRB_LINK) | TRB_TOGGLE | (control & TRB_CHAIN) | r->cycle;
        r->at = 0;
        r->cycle ^= 1;
    }

    return address;
}

static uint32_t ring_position(const struct ring *r)
{
    return virt_to_phys(&r->trbs[r->at]) | r->cycle;
}

/* ---- commands ---- */

/* 0 or -errno; the slot it was about, or that it was given, in *slot */
static int command(struct xhci *x, uint32_t low, uint32_t control, int *slot, int polled)
{
    uint32_t flags = irq_save();
    int r;

    x->commands_out[polled].done = 0;
    x->commands_out[polled].trb = ring_put(&x->commands, low, 0, 0, control | (slot != NULL ? (uint32_t) *slot << 24 : 0));
    x->doorbells[0] = 0;
    irq_restore(flags);
    r = usb_wait(&x->hc, &x->commands_out[polled].done, 2000, polled);
    x->commands_out[polled].trb = 0;
    if (r) {
        printk("usb%d: command %u got no answer\n", x->hc.number, TRB_GET_TYPE(control));
        return r;
    }
    if (x->commands_out[polled].code != CC_SUCCESS)
        return -EIO;
    if (slot != NULL)
        *slot = (int) x->commands_out[polled].slot;

    return 0;
}

static uint32_t *context(struct xhci *x, void *base, int n)
{
    return (uint32_t *) ((uint8_t *) base + (size_t) n * x->context_size);
}

static void put_slot_context(struct xhci *x, struct xdev *d)
{
    /* Of an input context: the flags come first */
    uint32_t *c = context(x, d->input, 1);

    memcpy(c, d->slot_flags, sizeof(d->slot_flags));
    c[0] = (c[0] & ~(0x1Fu << 27)) | (uint32_t) d->last_ep << 27;
    c[3] = 0;
}

static void put_ep_context(struct xhci *x, struct xdev *d, int ep, unsigned type, unsigned mps, unsigned interval)
{
    uint32_t *c = context(x, d->input, 1 + ep);

    memset(c, 0, x->context_size);
    c[0] = interval << 16;
    c[1] = 3u << 1 | type << 3 | mps << 16;
    c[2] = ring_position(&d->rings[ep]);
    c[4] = (type == 4 ? 8u : mps << 16 | mps);
}

/* Tells the controller about what is in the input context; add and drop have a bit for each context */
static int apply(struct xhci *x, struct xdev *d, int type, uint32_t add, uint32_t drop, int polled)
{
    uint32_t *c = d->input;
    int slot = d->slot;

    memset(c, 0, x->context_size);
    c[0] = drop;
    c[1] = add;
    put_slot_context(x, d);

    return command(x, virt_to_phys(d->input), TRB_TYPE(type), &slot, polled);
}

/* After a transfer that failed or that nobody waits for: the endpoint goes on from an empty ring */
static void restart_ep(struct xhci *x, struct xdev *d, int ep, int halted, int polled)
{
    int slot = d->slot;

    command(x, 0, TRB_TYPE(halted ? TRB_RESET_EP : TRB_STOP_EP) | (uint32_t) ep << 16, &slot, polled);
    slot = d->slot;
    command(x, ring_position(&d->rings[ep]), TRB_TYPE(TRB_SET_DEQUEUE) | (uint32_t) ep << 16, &slot, polled);
}

/* ---- ports ---- */

static unsigned port_reg(int port)
{
    return PORTSC + 0x10 * ((unsigned) port - 1);
}

static int xhci_port_status(struct usb_hc *hc, int port)
{
    struct xhci *x = XHCI(hc);
    uint32_t v = rd(x->regs, port_reg(port));

    if (v & PORT_CHANGES)
        wr(x->regs, port_reg(port), (v & PORT_KEEP) | (v & PORT_CHANGES));

    return (v & PORT_CCS ? PORT_CONNECTED : 0) | (v & PORT_CSC ? PORT_CHANGED : 0);
}

static int xhci_port_reset(struct usb_hc *hc, int port)
{
    static const int8_t speeds[] = { -1, USB_FULL, USB_LOW, USB_HIGH, USB_SUPER, USB_SUPER };
    struct xhci *x = XHCI(hc);
    uint32_t v = rd(x->regs, port_reg(port));

    /* The ports of USB 3 enable themselves */
    if (!(v & PORT_PED) || PORT_SPEED(v) < 4) {
        wr(x->regs, port_reg(port), (v & PORT_KEEP) | PORT_PR);
        for (int i = 0; i < 20; i++) {
            usb_msleep(10);
            v = rd(x->regs, port_reg(port));
            if (v & PORT_PRC)
                break;
        }
        wr(x->regs, port_reg(port), (v & PORT_KEEP) | (v & PORT_CHANGES & ~(uint32_t) PORT_CSC));
    }
    if (!(v & PORT_CCS) || !(v & PORT_PED) || PORT_SPEED(v) >= ARR_SIZE(speeds) || speeds[PORT_SPEED(v)] < 0)
        return -EIO;

    return speeds[PORT_SPEED(v)];
}

/* ---- devices ---- */

static void xhci_release(struct usb_dev *dev)
{
    struct xhci *x = XHCI(dev->hc);
    struct xdev *d = dev->hcpriv;
    int slot;

    if (d == NULL)
        return;
    if (d->slot != 0) {
        slot = d->slot;
        command(x, 0, TRB_TYPE(TRB_DISABLE_SLOT), &slot, 0);
        x->slots[d->slot] = NULL;
        x->dcbaa[2 * d->slot] = 0;
    }
    for (int i = 0; i <= ENDPOINTS; i++)
        ring_free(&d->rings[i]);
    if (d->context != NULL)
        pmm_free(virt_to_phys(d->context));
    if (d->input != NULL)
        pmm_free(virt_to_phys(d->input));
    kfree(d);
    dev->hcpriv = NULL;
}

static int xhci_set_address(struct usb_dev *dev)
{
    static const uint32_t speeds[] = { [USB_LOW] = 2, [USB_FULL] = 1, [USB_HIGH] = 3, [USB_SUPER] = 4 };
    struct xhci *x = XHCI(dev->hc);
    struct xdev *d = kcalloc(1, sizeof(*d));
    uintptr_t context_page = pmm_alloc_zero(), input_page = pmm_alloc_zero();
    int r;

    dev->hcpriv = d;
    if (d != NULL && context_page != 0)
        d->context = phys_to_virt(context_page);
    else if (context_page != 0)
        pmm_free(context_page);
    if (d != NULL && input_page != 0)
        d->input = phys_to_virt(input_page);
    else if (input_page != 0)
        pmm_free(input_page);
    if (d == NULL || d->context == NULL || d->input == NULL || ring_alloc(&d->rings[EP0]))
        return -ENOMEM;
    r = command(x, 0, TRB_TYPE(TRB_ENABLE_SLOT), &d->slot, 0);
    if (r || d->slot <= 0 || d->slot > x->nslots) {
        d->slot = 0;
        return r ? r : -EIO;
    }
    x->slots[d->slot] = d;
    x->dcbaa[2 * d->slot] = virt_to_phys(d->context);

    d->last_ep = EP0;
    d->slot_flags[0] = dev->route | speeds[dev->speed] << 20;
    d->slot_flags[1] = (uint32_t) dev->root_port << 16;
    if (dev->tt_hub != NULL)
        d->slot_flags[2] = (uint32_t) ((struct xdev *) dev->tt_hub->hcpriv)->slot | (uint32_t) dev->tt_port << 8;
    put_ep_context(x, d, EP0, 4, dev->mps0, 0);

    return apply(x, d, TRB_ADDRESS, BIT(0) | BIT(EP0), 0, 0);
}

static int xhci_set_mps0(struct usb_dev *dev)
{
    struct xhci *x = XHCI(dev->hc);
    struct xdev *d = dev->hcpriv;

    put_ep_context(x, d, EP0, 4, dev->mps0, 0);

    return apply(x, d, TRB_EVALUATE, BIT(EP0), 0, 0);
}

static int xhci_set_hub(struct usb_dev *dev, int nports, int think_time)
{
    struct xdev *d = dev->hcpriv;

    d->slot_flags[0] |= BIT(26);
    d->slot_flags[1] |= (uint32_t) nports << 24;
    if (dev->speed == USB_HIGH)
        d->slot_flags[2] |= (uint32_t) think_time << 16;

    return apply(XHCI(dev->hc), d, TRB_CONFIGURE, BIT(0), 0, 0);
}

/* ---- transfers ---- */

static int code_error(uint32_t code)
{
    return code == CC_STALL ? -EPIPE : -EIO;
}

static int xhci_control(struct usb_dev *dev, const struct usb_request *req, void *buf, int polled)
{
    struct xhci *x = XHCI(dev->hc);
    struct xdev *d = dev->hcpriv;
    struct ring *ring = &d->rings[EP0];
    int in = req->type & USB_IN, r;
    uint32_t setup[2], flags;

    if (x->controls[!polled].slot == d->slot)
        return -EBUSY;
    memcpy(setup, req, sizeof(setup));
    flags = irq_save();
    x->controls[polled].done = 0;
    x->controls[polled].slot = d->slot;
    x->controls[polled].data = x->controls[polled].left = 0;
    ring_put(ring, setup[0], setup[1], sizeof(setup),
             TRB_TYPE(TRB_SETUP) | TRB_IDT | (req->length == 0 ? 0 : in ? 3u << 16 : 2u << 16));
    if (req->length > 0)
        x->controls[polled].data = ring_put(ring, virt_to_phys(buf), 0, req->length,
                                   TRB_TYPE(TRB_DATA) | (in ? TRB_DIR_IN | TRB_ISP : 0));
    ring_put(ring, 0, 0, 0, TRB_TYPE(TRB_STATUS) | TRB_IOC | (in && req->length > 0 ? 0 : TRB_DIR_IN));
    x->doorbells[d->slot] = EP0;
    irq_restore(flags);

    r = usb_wait(&x->hc, &x->controls[polled].done, 1000, polled);
    x->controls[polled].slot = 0;
    if (r || x->controls[polled].code != CC_SUCCESS) {
        uint32_t code = x->controls[polled].code;

        restart_ep(x, d, EP0, !r, polled);
        return r ? r : code_error(code);
    }

    return (int) (req->length - x->controls[polled].left);
}

static int bulk_ep(const struct usb_bulk *bulk)
{
    return (bulk->address & 0x0F) * 2 + (bulk->address & USB_IN ? 1 : 0);
}

static void put_bulk_context(struct xhci *x, struct xdev *d, const struct usb_bulk *bulk)
{
    int ep = bulk_ep(bulk);
    uint32_t *c = context(x, d->input, 1 + ep);

    put_ep_context(x, d, ep, bulk->address & USB_IN ? 6 : 2, bulk->mps, 0);
    c[1] |= (uint32_t) bulk->burst << 8;
    c[4] = 3072;            /* what a transfer has on average, for the calculations of the controller */
}

static int xhci_bulk_open(struct usb_bulk *bulk)
{
    struct xhci *x = XHCI(bulk->dev->hc);
    struct xdev *d = bulk->dev->hcpriv;
    int ep = bulk_ep(bulk), before = d->last_ep, r;

    if (ring_alloc(&d->rings[ep]))
        return -ENOMEM;
    put_bulk_context(x, d, bulk);
    d->last_ep = MAX(d->last_ep, ep);
    r = apply(x, d, TRB_CONFIGURE, BIT(0) | 1u << ep, 0, 0);
    if (r) {
        d->last_ep = before;
        ring_free(&d->rings[ep]);
    }

    return r;
}

/* Out and in again: the only way to have it start from the first packet if it hasn't halted */
static int xhci_bulk_reset(struct usb_bulk *bulk)
{
    struct xhci *x = XHCI(bulk->dev->hc);
    struct xdev *d = bulk->dev->hcpriv;
    int ep = bulk_ep(bulk);

    put_bulk_context(x, d, bulk);

    return apply(x, d, TRB_CONFIGURE, BIT(0) | 1u << ep, 1u << ep, 1);
}

static int xhci_bulk(struct usb_bulk *bulk, void *buf, size_t len, unsigned ms)
{
    struct xhci *x = XHCI(bulk->dev->hc);
    struct xdev *d = bulk->dev->hcpriv;
    int ep = bulk_ep(bulk), in = bulk->address & USB_IN, n = 0, r;
    uint32_t flags = irq_save(), address = virt_to_phys(buf);

    for (size_t at = 0; at < len; n++) {
        size_t chunk = MIN(len - at, (size_t) (0x10000 - (address & 0xFFFF))), left = len - at - chunk;
        uint32_t packets = (uint32_t) MIN((left + bulk->mps - 1) / bulk->mps, (size_t) 31);

        x->bulk.lengths[n] = chunk;
        x->bulk.trbs[n] = ring_put(&d->rings[ep], address, 0, chunk | packets << 17,
                                   TRB_TYPE(TRB_NORMAL) | (in ? TRB_ISP : 0) | (left > 0 ? TRB_CHAIN : TRB_IOC));
        address += chunk;
        at += chunk;
    }
    x->bulk.n = n;
    x->bulk.done = 0;
    x->bulk.transferred = 0;
    x->bulk.slot = d->slot;
    x->bulk.ep = ep;
    x->doorbells[d->slot] = (uint32_t) ep;
    irq_restore(flags);

    r = usb_wait(&x->hc, &x->bulk.done, ms, 1);
    x->bulk.slot = 0;
    if (r || (x->bulk.code != CC_SUCCESS && x->bulk.code != CC_SHORT)) {
        restart_ep(x, d, ep, !r, 1);
        return r ? r : code_error(x->bulk.code);
    }

    return (int) x->bulk.transferred;
}

static void bulk_event(struct xhci *x, uint32_t trb, uint32_t code, uint32_t left)
{
    size_t before = 0;

    if (x->bulk.done)
        return;
    for (int i = 0; i < x->bulk.n; i++) {
        if (x->bulk.trbs[i] == trb) {
            x->bulk.transferred = before + x->bulk.lengths[i] - MIN(left, x->bulk.lengths[i]);
            x->bulk.code = code;
            x->bulk.done = 1;
            return;
        }
        before += x->bulk.lengths[i];
    }
}

static void arm(struct xhci *x, struct xdev *d, int ep)
{
    struct usb_pipe *pipe = d->pipes[ep];

    ring_put(&d->rings[ep], virt_to_phys(pipe->buf), 0, pipe->mps, TRB_TYPE(TRB_NORMAL) | TRB_IOC | TRB_ISP);
    x->doorbells[d->slot] = (uint32_t) ep;
}

static int xhci_pipe_open(struct usb_pipe *pipe)
{
    struct xhci *x = XHCI(pipe->dev->hc);
    struct xdev *d = pipe->dev->hcpriv;
    int ep = pipe->endpoint * 2 + 1, before = d->last_ep, r;
    unsigned interval = 3;
    uint32_t flags;

    if (ring_alloc(&d->rings[ep]))
        return -ENOMEM;
    /* As a power of two, of 125 us */
    while ((1u << (interval - 3)) < usb_interval(pipe, 128))
        interval++;
    put_ep_context(x, d, ep, 7, pipe->mps, interval);
    d->last_ep = MAX(d->last_ep, ep);
    r = apply(x, d, TRB_CONFIGURE, BIT(0) | 1u << ep, 0, 0);
    if (r) {
        d->last_ep = before;
        ring_free(&d->rings[ep]);
        return r;
    }
    flags = irq_save();
    d->pipes[ep] = pipe;
    arm(x, d, ep);
    irq_restore(flags);

    return 0;
}

static void xhci_pipe_close(struct usb_pipe *pipe)
{
    struct xhci *x = XHCI(pipe->dev->hc);
    struct xdev *d = pipe->dev->hcpriv;
    int ep = pipe->endpoint * 2 + 1, slot = d->slot;

    d->pipes[ep] = NULL;
    /* It fails if the endpoint has halted, which is as good */
    command(x, 0, TRB_TYPE(TRB_STOP_EP) | (uint32_t) ep << 16, &slot, 0);
    apply(x, d, TRB_CONFIGURE, BIT(0), 1u << ep, 0);
    ring_free(&d->rings[ep]);
}

static void transfer_event(struct xhci *x, const struct trb *t)
{
    int slot = (int) (t->control >> 24), ep = (t->control >> 16) & 0x1F;
    uint32_t code = t->status >> 24, left = t->status & 0xFFFFFF;
    struct xdev *d = slot <= x->nslots ? x->slots[slot] : NULL;
    struct usb_pipe *pipe;

    if (code == CC_STOPPED || code == CC_STOPPED_LENGTH || d == NULL)
        return;
    if (ep == EP0) {
        for (int i = 0; i < 2; i++) {
            if (slot != x->controls[i].slot)
                continue;
            if (t->low == x->controls[i].data && x->controls[i].data != 0 && code == CC_SHORT) {
                /* The last stage is still to come */
                x->controls[i].left = left;
                continue;
            }
            x->controls[i].code = code;
            x->controls[i].done = 1;
            wake_up(&x->hc.wait);
        }
        return;
    }
    if (slot == x->bulk.slot && ep == x->bulk.ep) {
        bulk_event(x, t->low, code, left);
        return;
    }
    pipe = d->pipes[ep];
    if (pipe == NULL)
        return;
    if (code == CC_SUCCESS || code == CC_SHORT) {
        if (usb_pipe_done(pipe, (int) (pipe->mps - left)))
            arm(x, d, ep);
        return;
    }
    /* Any error halts the endpoint, and it takes a command to start it: as if the device had asked for it */
    usb_pipe_done(pipe, -EPIPE);
}

static void xhci_irq(struct usb_hc *hc)
{
    struct xhci *x = XHCI(hc);
    struct ring *r = &x->events;
    uint32_t status = rd(x->regs, USBSTS);
    int any = 0;

    if (status == 0xFFFFFFFFu)
        return;
    if (status & (STS_EINT | STS_PCD))
        wr(x->regs, USBSTS, status & (STS_EINT | STS_PCD));
    if (rd(x->runtime, IMAN) & IMAN_IP)
        wr(x->runtime, IMAN, IMAN_IE | IMAN_IP);
    while ((r->trbs[r->at].control & TRB_CYCLE) == r->cycle) {
        struct trb t = r->trbs[r->at];

        if (++r->at == RING_TRBS) {
            r->at = 0;
            r->cycle ^= 1;
        }
        any = 1;
        switch (TRB_GET_TYPE(t.control)) {
        case TRB_EV_TRANSFER:
            transfer_event(x, &t);
            break;
        case TRB_EV_COMMAND:
            for (int i = 0; i < 2; i++) {
                if (t.low != x->commands_out[i].trb || x->commands_out[i].done)
                    continue;
                x->commands_out[i].code = t.status >> 24;
                x->commands_out[i].slot = t.control >> 24;
                x->commands_out[i].done = 1;
                wake_up(&x->hc.wait);
            }
            break;
        case TRB_EV_PORT:
            usb_kick();
            break;
        }
    }
    if (any)
        wr64(x->runtime, ERDP, virt_to_phys(&r->trbs[r->at]) | ERDP_BUSY);
}

static const struct usb_hc_ops xhci_ops = {
    .name = "xHCI",
    .port_status = xhci_port_status,
    .port_reset = xhci_port_reset,
    .set_address = xhci_set_address,
    .set_mps0 = xhci_set_mps0,
    .set_hub = xhci_set_hub,
    .release = xhci_release,
    .control = xhci_control,
    .pipe_open = xhci_pipe_open,
    .pipe_close = xhci_pipe_close,
    .bulk_open = xhci_bulk_open,
    .bulk = xhci_bulk,
    .bulk_reset = xhci_bulk_reset,
    .irq = xhci_irq,
};

/* ---- start ---- */

static int wait_clear(volatile uint8_t *base, unsigned reg, uint32_t bits, int us)
{
    for (int i = 0; i < us; i++) {
        if (!(rd(base, reg) & bits))
            return 0;
        io_delay();
    }

    return -ETIMEDOUT;
}

static void take_over(struct xhci *x)
{
    unsigned at = HCC1_XECP(rd(x->caps, HCCPARAMS1));

    for (int n = 0; at != 0 && at < MMIO_SIZE - 8 && n < 64; n++) {
        uint32_t v = rd(x->caps, at);

        if ((v & 0xFF) == XCAP_LEGACY) {
            wr(x->caps, at, v | LEGACY_OS);
            wait_clear(x->caps, at, LEGACY_BIOS, 500000);
            /* No SMIs: the enable bits are off, and what is pending gets cleared */
            wr(x->caps, at + 4, (rd(x->caps, at + 4) & 0x1F1FEEu) | 0xE0000000u);
        }
        if ((v >> 8 & 0xFF) == 0)
            break;
        at += (v >> 8 & 0xFF) * 4;
    }
}

/* The chipsets of the first years could connect the ports to an EHCI too: we want them all */
static void take_intel_ports(const struct pci_func *f)
{
    static const uint16_t ids[] = { 0x1E31, 0x8C31, 0x9C31, 0x9CB1, 0x8CB1 };

    if (f->vendor_id != 0x8086)
        return;
    for (size_t i = 0; i < ARR_SIZE(ids); i++)
        if (f->device_id == ids[i]) {
            pci_func_write(f, 0xD8, pci_func_read(f, 0xDC));    /* super speed */
            pci_func_write(f, 0xD0, pci_func_read(f, 0xD4));
        }
}

static int setup(struct xhci *x)
{
    uint32_t hcs1 = rd(x->caps, HCSPARAMS1), pads = HCS2_SCRATCHPADS(rd(x->caps, HCSPARAMS2));
    uintptr_t frame, pad;
    uint32_t *list;

    x->nslots = (int) HCS1_SLOTS(hcs1);
    x->hc.nports = (int) HCS1_PORTS(hcs1);
    x->context_size = rd(x->caps, HCCPARAMS1) & HCC1_CSZ ? 64 : 32;
    x->slots = kcalloc((size_t) x->nslots + 1, sizeof(*x->slots));
    frame = pmm_alloc_zero();
    if (x->slots == NULL || frame == 0 || ring_alloc(&x->commands) || ring_alloc(&x->events))
        return -ENOMEM;
    x->dcbaa = phys_to_virt(frame);

    frame = pmm_alloc_zero();
    if (frame == 0)
        return -ENOMEM;
    x->erst = phys_to_virt(frame);
    x->erst[0].low = virt_to_phys(x->events.trbs);
    x->erst[0].size = RING_TRBS;

    /* Memory for the controller itself */
    if (pads > 0) {
        frame = pmm_alloc_zero();
        if (frame == 0 || pads > PAGE_SIZE / 8)
            return -ENOMEM;
        list = phys_to_virt(frame);
        for (uint32_t i = 0; i < pads; i++) {
            pad = pmm_alloc_zero();
            if (pad == 0)
                return -ENOMEM;
            list[2 * i] = pad;
        }
        x->dcbaa[0] = frame;
    }

    return 0;
}

void xhci_attach(const struct pci_func *f)
{
    struct xhci *x = kcalloc(1, sizeof(*x));

    if (x == NULL || (x->caps = usb_map(f, MMIO_SIZE)) == NULL)
        goto fail;
    x->hc.ops = &xhci_ops;
    x->hc.pci = *f;
    pci_func_write_word(f, PCI_COMMAND, (uint16_t) (pci_func_read(f, PCI_COMMAND) | PCI_CMD_MEM | PCI_CMD_MASTER));
    x->regs = x->caps + *x->caps;
    x->runtime = x->caps + (rd(x->caps, RTSOFF) & ~0x1Fu);
    x->doorbells = (volatile uint32_t *) (x->caps + (rd(x->caps, DBOFF) & ~3u));
    take_over(x);
    take_intel_ports(f);

    wr(x->regs, USBCMD, rd(x->regs, USBCMD) & ~(uint32_t) (CMD_RUN | CMD_INTE));
    for (int i = 0; i < 20000 && !(rd(x->regs, USBSTS) & STS_HCH); i++)
        io_delay();
    wr(x->regs, USBCMD, CMD_HCRST);
    /* Some need a pause before the first read */
    for (int i = 0; i < 1000; i++)
        io_delay();
    if (wait_clear(x->regs, USBCMD, CMD_HCRST, 1000000) || wait_clear(x->regs, USBSTS, STS_CNR, 1000000) ||
        !(rd(x->regs, PAGESIZE) & 1) || setup(x))
        goto fail;

    wr(x->regs, CONFIG, (uint32_t) x->nslots);
    wr(x->regs, DNCTRL, 0);
    wr64(x->regs, DCBAAP, virt_to_phys(x->dcbaa));
    wr64(x->regs, CRCR, ring_position(&x->commands));
    wr(x->runtime, ERSTSZ, 1);
    wr64(x->runtime, ERDP, virt_to_phys(x->events.trbs));
    wr64(x->runtime, ERSTBA, virt_to_phys(x->erst));
    wr(x->runtime, IMOD, 0);
    wr(x->runtime, IMAN, IMAN_IE | IMAN_IP);
    for (int port = 1; port <= x->hc.nports; port++)
        wr(x->regs, port_reg(port), (rd(x->regs, port_reg(port)) & PORT_KEEP) | PORT_PP);
    usb_register(&x->hc);
    wr(x->regs, USBCMD, CMD_RUN | CMD_INTE);
    return;
fail:
    printk("xhci: can't use the controller at %02x:%02x.%d\n", f->bus, f->device, f->function);
}
