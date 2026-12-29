/*
 * OHCI: the USB 1 controller of everybody but Intel and VIA. Endpoints
 * (struct ed) have a queue of transfers (struct td), whatever their size;
 * those that are over come back in a list. Low and full speed.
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

/* Registers */
#define HC_CONTROL          0x04
#define HC_COMMAND_STATUS   0x08
#define HC_INT_STATUS       0x0C
#define HC_INT_ENABLE       0x10
#define HC_INT_DISABLE      0x14
#define HC_HCCA             0x18
#define HC_CONTROL_HEAD     0x20
#define HC_CONTROL_CURRENT  0x24
#define HC_BULK_HEAD        0x28
#define HC_BULK_CURRENT     0x2C
#define HC_FM_INTERVAL      0x34
#define HC_PERIODIC_START   0x40
#define HC_LS_THRESHOLD     0x44
#define HC_RH_DESC_A        0x48
#define HC_RH_STATUS        0x50
#define HC_RH_PORT          0x54

#define CONTROL_RATIO       3u          /* four control transfers for each one of the others */
#define CONTROL_PLE         BIT(2)
#define CONTROL_CLE         BIT(4)
#define CONTROL_BLE         BIT(5)
#define CONTROL_STATE       (3u << 6)
#define CONTROL_OPERATIONAL (2u << 6)
#define CONTROL_IR          BIT(8)      /* its interrupts go to the BIOS, as SMI */
#define COMMAND_HCR         BIT(0)
#define COMMAND_CLF         BIT(1)
#define COMMAND_BLF         BIT(2)
#define COMMAND_OCR         BIT(3)

#define INT_WDH             BIT(1)
#define INT_UE              BIT(4)
#define INT_RHSC            BIT(6)
#define INT_MIE             0x80000000u

#define RH_STATUS_LPSC      BIT(16)

#define PORT_CCS            BIT(0)
#define PORT_PES            BIT(1)
#define PORT_PRS            BIT(4)
#define PORT_PPS            BIT(8)
#define PORT_LSDA           BIT(9)
#define PORT_CSC            BIT(16)
#define PORT_PRSC           BIT(20)
#define PORT_CHANGES        (0x1Fu << 16)

struct ed {
    volatile uint32_t flags;
    volatile uint32_t tail;
    volatile uint32_t head;
    volatile uint32_t next;
} __aligned(16);

#define ED_OUT              (1u << 11)
#define ED_IN               (2u << 11)
#define ED_LOW_SPEED        BIT(13)
#define ED_SKIP             BIT(14)
#define ED_HALTED           BIT(0)      /* in head */
#define ED_TOGGLE           BIT(1)      /* in head */

struct td {
    volatile uint32_t flags;
    volatile uint32_t buffer;           /* 0 at the end, if it was filled */
    volatile uint32_t next;
    volatile uint32_t end;
    /* Not of the controller */
    uint32_t start;
    size_t len;
    struct ohci_pipe *owner;            /* NULL: of a queue */
    struct ohci_queue *queue;
    volatile int retired;
} __aligned(32);

#define TD_ROUNDING         BIT(18)     /* less data than room is fine */
#define TD_SETUP            0u
#define TD_OUT              (1u << 19)
#define TD_IN               (2u << 19)
#define TD_NO_INTERRUPT     (7u << 21)
#define TD_TOGGLE_0         (2u << 24)
#define TD_TOGGLE_1         (3u << 24)
#define TD_NOT_ACCESSED     (0xFu << 28)
#define TD_CONDITION(f)     ((f) >> 28)
#define CC_STALL            4
#define CC_UNDERRUN         9

/* What the controller reads and writes at every frame */
struct hcca {
    volatile uint32_t interrupts[32];
    volatile uint16_t frame, pad;
    volatile uint32_t done_head;
    uint8_t reserved[116];
} __aligned(256);

#define LEVELS              6           /* 1, 2, 4... 32 ms */

struct ohci_pipe {
    struct ed ed;
    struct td td[2];                    /* one is the empty one that ends the queue */
    int current;
    struct usb_pipe *pipe;
    struct ed *level;
};

/* Pages of a bulk transfer and the empty TD that ends the queue; a control one takes four */
#define TDS_MAX             (USB_BULK_MAX / PAGE_SIZE + 1)

/* Control and bulk transfers, one at a time */
struct ohci_queue {
    struct ed *control, *bulk;
    struct td *tds;
    struct usb_request setup;
    volatile int done;
    int last;                           /* -1: nothing is under way */
};

struct ohci {
    struct usb_hc hc;
    volatile uint8_t *regs;
    struct hcca *hcca;
    struct ed *skeleton;                /* as in uhci.c, by interval */
    struct ohci_queue queues[2];        /* of the thread, polled */
};

#define OHCI(HC)            ((struct ohci *) (HC))

static uint32_t rd(struct ohci *o, unsigned reg)
{
    return *(volatile uint32_t *) (o->regs + reg);
}

static void wr(struct ohci *o, unsigned reg, uint32_t v)
{
    *(volatile uint32_t *) (o->regs + reg) = v;
}

static unsigned port_reg(int port)
{
    return HC_RH_PORT + 4 * ((unsigned) port - 1);
}

static int ohci_port_status(struct usb_hc *hc, int port)
{
    struct ohci *o = OHCI(hc);
    uint32_t v = rd(o, port_reg(port));

    if (v & PORT_CHANGES)
        wr(o, port_reg(port), v & PORT_CHANGES);

    return (v & PORT_CCS ? PORT_CONNECTED : 0) | (v & PORT_CSC ? PORT_CHANGED : 0);
}

static int ohci_port_reset(struct usb_hc *hc, int port)
{
    struct ohci *o = OHCI(hc);
    uint32_t v;

    /* The controller does 10 ms of the 50 */
    for (int i = 0; i < 5; i++) {
        wr(o, port_reg(port), PORT_PRS);
        for (int k = 0; k < 10; k++) {
            usb_msleep(10);
            v = rd(o, port_reg(port));
            if (v & PORT_PRSC)
                break;
        }
        if (!(v & PORT_PRSC))
            return -ETIMEDOUT;
        wr(o, port_reg(port), PORT_PRSC);
    }
    if (!(v & PORT_CCS) || !(v & PORT_PES))
        return -EIO;

    return v & PORT_LSDA ? USB_LOW : USB_FULL;
}

/* ---- transfers ---- */

static uint32_t ed_flags(const struct usb_dev *dev, unsigned ep, unsigned mps)
{
    return dev->address | ep << 7 | mps << 16 | (dev->speed == USB_LOW ? ED_LOW_SPEED : 0);
}

static void fill_td(struct td *td, uint32_t flags, uint32_t buf, size_t len, const struct td *next)
{
    td->flags = flags | TD_NOT_ACCESSED;
    td->start = td->buffer = len > 0 ? buf : 0;
    td->end = len > 0 ? buf + len - 1 : 0;
    td->len = len;
    td->next = virt_to_phys(next);
    td->retired = 0;
}

static size_t td_length(const struct td *td)
{
    return td->buffer == 0 ? td->len : td->buffer - td->start;
}

static int td_error(const struct td *td)
{
    return TD_CONDITION(td->flags) == CC_STALL ? -EPIPE : -EIO;
}

/* Has the controller do the TDs from 0 to last, with an endpoint: 0 or -ETIMEDOUT */
static int run(struct ohci *o, struct ohci_queue *q, struct ed *ed, uint32_t flags, int toggle, int last, unsigned ms,
               int polled)
{
    int r;

    for (int i = 0; i <= last; i++)
        q->tds[i].queue = q;
    q->done = 0;
    q->last = last;
    ed->tail = virt_to_phys(&q->tds[last + 1]);
    ed->head = virt_to_phys(&q->tds[0]) | (toggle ? ED_TOGGLE : 0);
    /* Without ED_SKIP: now it is the controller's */
    ed->flags = flags;
    wr(o, HC_COMMAND_STATUS, ed == q->bulk ? COMMAND_BLF : COMMAND_CLF);
    r = usb_wait(&o->hc, &q->done, ms, polled);
    q->last = -1;
    ed->flags = ED_SKIP;
    if (r) {
        /* It leaves it by the end of the frame, and gives back what it had done */
        uint32_t irq;

        usb_pause(4, polled);
        irq = irq_save();
        o->hc.ops->irq(&o->hc);
        irq_restore(irq);
    }

    return r;
}

static int ohci_control(struct usb_dev *dev, const struct usb_request *req, void *buf, int polled)
{
    struct ohci *o = OHCI(dev->hc);
    struct ohci_queue *q = &o->queues[polled];
    struct td *t = q->tds;
    int in = req->type & USB_IN, n = 0, r;
    size_t done = 0;

    q->setup = *req;
    fill_td(&t[n], TD_SETUP | TD_TOGGLE_0 | TD_NO_INTERRUPT, virt_to_phys(&q->setup), sizeof(q->setup), &t[n + 1]);
    n++;
    if (req->length > 0) {
        fill_td(&t[n], (in ? TD_IN | TD_ROUNDING : TD_OUT) | TD_TOGGLE_1 | TD_NO_INTERRUPT, virt_to_phys(buf),
                req->length, &t[n + 1]);
        n++;
    }
    fill_td(&t[n], (in && req->length > 0 ? TD_OUT : TD_IN) | TD_TOGGLE_1, 0, 0, &t[n + 1]);
    r = run(o, q, q->control, ed_flags(dev, 0, dev->mps0), 0, n, 1000, polled);
    q->control->head = q->control->tail;
    for (int i = 0; i <= n; i++) {
        if (!t[i].retired)
            return r ? r : -EIO;
        if (TD_CONDITION(t[i].flags) != 0)
            return td_error(&t[i]);
        if (i > 0 && i < n)
            done = td_length(&t[i]);
    }

    return (int) done;
}

static int bulk_piece(struct usb_bulk *bulk, uint8_t *buf, size_t len, unsigned ms)
{
    struct ohci *o = OHCI(bulk->dev->hc);
    struct ohci_queue *q = &o->queues[1];
    struct td *t = q->tds;
    int in = bulk->address & USB_IN, n = 0, r;
    size_t done = 0;

    /* A TD can touch two pages. Each one interrupts: those that don't stay in a list of the controller,
       which must be empty before they are used again. A short packet is an error, that stops the queue,
       except in the last one */
    for (size_t at = 0; at < len; n++) {
        size_t chunk = MIN(len - at, (size_t) PAGE_SIZE);

        fill_td(&t[n], (in ? TD_IN : TD_OUT) | (in && at + chunk == len ? TD_ROUNDING : 0), virt_to_phys(buf) + at,
                chunk, &t[n + 1]);
        at += chunk;
    }
    r = run(o, q, q->bulk, ed_flags(bulk->dev, bulk->address & 0x0F, bulk->mps) | (in ? ED_IN : ED_OUT), bulk->toggle,
            n - 1, ms, 1);
    bulk->toggle = (q->bulk->head & ED_TOGGLE) != 0;
    q->bulk->head = q->bulk->tail;
    for (int i = 0; i < n; i++) {
        uint32_t condition = TD_CONDITION(t[i].flags);

        if (!t[i].retired)
            return r ? r : (int) done;
        if (condition != 0 && condition != CC_UNDERRUN)
            return td_error(&t[i]);
        done += td_length(&t[i]);
    }

    return (int) done;
}

/*
 * A frame has room for 19 packets. QEMU has no such limit, and after 33 for the
 * same endpoint it takes the queue for an endless one and stops the controller
 */
#define OUT_PACKETS     32

static int ohci_bulk(struct usb_bulk *bulk, void *buf, size_t len, unsigned ms)
{
    size_t piece = bulk->address & USB_IN ? len : (size_t) OUT_PACKETS * bulk->mps, done = 0;

    while (done < len) {
        size_t n = MIN(len - done, piece);
        int r = bulk_piece(bulk, (uint8_t *) buf + done, n, ms);

        if (r < 0)
            return r;
        done += (size_t) r;
        if ((size_t) r < n)
            break;
    }

    return (int) done;
}

static void arm(struct ohci_pipe *p)
{
    struct td *td = &p->td[p->current], *end = &p->td[!p->current];

    /* The empty one becomes the transfer, and the other the empty one */
    fill_td(td, TD_IN | TD_ROUNDING, virt_to_phys(p->pipe->buf), p->pipe->mps, end);
    td->owner = p;
    p->ed.tail = virt_to_phys(end);
}

static int ohci_pipe_open(struct usb_pipe *pipe)
{
    struct ohci *o = OHCI(pipe->dev->hc);
    struct ohci_pipe *p = aligned_kalloc(32, sizeof(*p));
    unsigned interval = usb_interval(pipe, 1u << (LEVELS - 1)), level = 0;
    uint32_t flags;

    if (p == NULL)
        return -ENOMEM;
    memset(p, 0, sizeof(*p));
    while ((1u << level) < interval)
        level++;
    p->pipe = pipe;
    p->level = &o->skeleton[level];
    pipe->hcpriv = p;
    p->ed.flags = ed_flags(pipe->dev, pipe->endpoint, pipe->mps) | ED_IN;
    p->ed.head = virt_to_phys(&p->td[0]);
    arm(p);
    flags = irq_save();
    p->ed.next = p->level->next;
    p->level->next = virt_to_phys(&p->ed);
    irq_restore(flags);

    return 0;
}

static void ohci_pipe_close(struct usb_pipe *pipe)
{
    struct ohci *o = OHCI(pipe->dev->hc);
    struct ohci_pipe *p = pipe->hcpriv;
    uint32_t flags = irq_save();
    struct ed *ed;

    p->ed.flags |= ED_SKIP;
    for (ed = p->level; ed->next != virt_to_phys(&p->ed); ed = phys_to_virt(ed->next))
        ;
    ed->next = p->ed.next;
    irq_restore(flags);
    /* The controller leaves it by the end of the frame, and tells of what it did by the end of the next one */
    usb_msleep(4);
    flags = irq_save();
    o->hc.ops->irq(&o->hc);
    irq_restore(flags);
    kfree(p);
}

static void retire(struct ohci *o, struct td *td)
{
    struct ohci_pipe *p = td->owner;
    int go_on;

    td->retired = 1;
    if (p == NULL) {
        struct ohci_queue *q = td->queue;

        if (q->last >= 0 && (td == &q->tds[q->last] || TD_CONDITION(td->flags) != 0)) {
            q->done = 1;
            wake_up(&o->hc.wait);
        }
        return;
    }
    if (p->ed.flags & ED_SKIP)
        return;
    if (TD_CONDITION(td->flags) == 0 || TD_CONDITION(td->flags) == CC_UNDERRUN)
        go_on = usb_pipe_done(p->pipe, (int) td_length(td));
    else
        go_on = usb_pipe_done(p->pipe, td_error(td));
    if (!go_on) {
        p->ed.flags |= ED_SKIP;
        return;
    }
    p->current ^= 1;
    arm(p);
    /* An error stops the queue */
    if (p->ed.head & ED_HALTED)
        p->ed.head &= ~(uint32_t) ED_HALTED;
}

static void ohci_irq(struct usb_hc *hc)
{
    struct ohci *o = OHCI(hc);
    uint32_t status = rd(o, HC_INT_STATUS), at, prev = 0;

    if (status == 0xFFFFFFFFu || !(status & (INT_WDH | INT_RHSC | INT_UE)))
        return;
    if (status & INT_WDH) {
        /* The last one that ended comes first */
        at = o->hcca->done_head & ~0xFu;
        while (at != 0) {
            struct td *td = phys_to_virt(at);
            uint32_t next = td->next & ~0xFu;

            td->next = prev;
            prev = at;
            at = next;
        }
        o->hcca->done_head = 0;
    }
    wr(o, HC_INT_STATUS, status & (INT_WDH | INT_RHSC | INT_UE));
    if (status & INT_RHSC)
        usb_kick();
    if (status & INT_UE) {
        printk("usb%d: the controller has stopped\n", hc->number);
        wr(o, HC_INT_DISABLE, INT_UE);
    }
    while (prev != 0) {
        struct td *td = phys_to_virt(prev);

        prev = td->next;
        retire(o, td);
    }
}

static const struct usb_hc_ops ohci_ops = {
    .name = "OHCI",
    .port_status = ohci_port_status,
    .port_reset = ohci_port_reset,
    .control = ohci_control,
    .pipe_open = ohci_pipe_open,
    .pipe_close = ohci_pipe_close,
    .bulk = ohci_bulk,
    .irq = ohci_irq,
};

static int setup(struct ohci *o)
{
    o->hcca = aligned_kalloc(256, sizeof(*o->hcca));
    o->skeleton = aligned_kalloc(16, (LEVELS + 3) * sizeof(struct ed));
    if (o->hcca == NULL || o->skeleton == NULL)
        return -ENOMEM;
    memset(o->hcca, 0, sizeof(*o->hcca));
    memset(o->skeleton, 0, (LEVELS + 3) * sizeof(struct ed));
    for (int i = 0; i < 2; i++) {
        o->queues[i].control = &o->skeleton[LEVELS + i];
        o->queues[i].control->flags = ED_SKIP;
        o->queues[i].last = -1;
        o->queues[i].tds = aligned_kalloc(32, TDS_MAX * sizeof(struct td));
        if (o->queues[i].tds == NULL)
            return -ENOMEM;
        memset(o->queues[i].tds, 0, TDS_MAX * sizeof(struct td));
    }
    o->queues[0].control->next = virt_to_phys(o->queues[1].control);
    o->queues[1].bulk = &o->skeleton[LEVELS + 2];
    o->queues[1].bulk->flags = ED_SKIP;
    for (int i = 0; i < LEVELS; i++) {
        o->skeleton[i].flags = ED_SKIP;
        o->skeleton[i].next = i > 0 ? virt_to_phys(&o->skeleton[i - 1]) : 0;
    }
    for (unsigned i = 0; i < 32; i++) {
        int level = 0;

        while (level + 1 < LEVELS && (i & (1u << level)) == 0)
            level++;
        o->hcca->interrupts[i] = virt_to_phys(&o->skeleton[level]);
    }

    return 0;
}

static void take_over(struct ohci *o)
{
    if (!(rd(o, HC_CONTROL) & CONTROL_IR))
        return;
    wr(o, HC_INT_ENABLE, INT_MIE | BIT(30));    /* change of ownership */
    wr(o, HC_COMMAND_STATUS, COMMAND_OCR);
    for (int i = 0; i < 500000 && (rd(o, HC_CONTROL) & CONTROL_IR); i++)
        io_delay();
}

void ohci_attach(const struct pci_func *f)
{
    struct ohci *o = kcalloc(1, sizeof(*o));
    uint32_t interval;

    if (o == NULL || (o->regs = usb_map(f, 4096)) == NULL || setup(o)) {
        printk("ohci: can't use the controller at %02x:%02x.%d\n", f->bus, f->device, f->function);
        return;
    }
    o->hc.ops = &ohci_ops;
    o->hc.pci = *f;
    pci_func_write_word(f, PCI_COMMAND, (uint16_t) (pci_func_read(f, PCI_COMMAND) | PCI_CMD_MEM | PCI_CMD_MASTER));

    take_over(o);
    wr(o, HC_INT_DISABLE, 0xFFFFFFFFu);
    interval = rd(o, HC_FM_INTERVAL) & 0x3FFF;
    if (interval < 11000 || interval > 12999)
        interval = 11999;       /* bits in a millisecond */
    /* Every device forgets what the BIOS did with it, and the ports that it switched off come back */
    wr(o, HC_CONTROL, 0);
    for (int i = 0; i < 50000; i++)
        io_delay();
    wr(o, HC_COMMAND_STATUS, COMMAND_HCR);
    for (int i = 0; i < 100 && (rd(o, HC_COMMAND_STATUS) & COMMAND_HCR); i++)
        io_delay();

    wr(o, HC_FM_INTERVAL, ((interval - 210) * 6 / 7) << 16 | interval);
    wr(o, HC_PERIODIC_START, interval * 9 / 10);
    wr(o, HC_LS_THRESHOLD, 0x628);
    wr(o, HC_HCCA, virt_to_phys(o->hcca));
    wr(o, HC_CONTROL_HEAD, virt_to_phys(o->queues[0].control));
    wr(o, HC_CONTROL_CURRENT, 0);
    wr(o, HC_BULK_HEAD, virt_to_phys(o->queues[1].bulk));
    wr(o, HC_BULK_CURRENT, 0);
    wr(o, HC_CONTROL, CONTROL_RATIO | CONTROL_PLE | CONTROL_CLE | CONTROL_BLE | CONTROL_OPERATIONAL);
    wr(o, HC_RH_STATUS, RH_STATUS_LPSC);
    o->hc.nports = (int) MIN(rd(o, HC_RH_DESC_A) & 0xFF, 15u);
    for (int port = 1; port <= o->hc.nports; port++)
        wr(o, port_reg(port), PORT_PPS);
    wr(o, HC_INT_STATUS, 0xFFFFFFFFu);
    usb_register(&o->hc);
    wr(o, HC_INT_ENABLE, INT_MIE | INT_WDH | INT_RHSC | INT_UE);
}
