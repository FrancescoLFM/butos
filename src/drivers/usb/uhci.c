/*
 * UHCI: the USB 1 controller of Intel and VIA chipsets, up to the ICH9. It is a
 * simple one: every millisecond it follows a list of queues that starts at the
 * entry of that millisecond in the frame list, and runs the packets it finds.
 * Low and full speed.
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

/* Registers, in I/O space */
#define USBCMD          0x00
#define USBSTS          0x02
#define USBINTR         0x04
#define FRNUM           0x06
#define FRBASEADD       0x08
#define SOFMOD          0x0C
#define PORTSC1         0x10

#define CMD_RUN         BIT(0)
#define CMD_HCRESET     BIT(1)
#define CMD_CONFIGURED  BIT(6)
#define CMD_MAXP64      BIT(7)
#define STS_ALL         0x3F
#define STS_HALTED      BIT(5)
#define INTR_ALL        0x0F

#define PORT_CCS        BIT(0)
#define PORT_CSC        BIT(1)      /* cleared by writing 1, like the next one */
#define PORT_PE         BIT(2)
#define PORT_PEC        BIT(3)
#define PORT_LOW_SPEED  BIT(8)
#define PORT_PR         BIT(9)
#define PORT_ALWAYS_1   BIT(7)

/* PCI register: who gets the interrupts of the controller, the BIOS (as SMI) or us */
#define LEGSUP          0xC0
#define LEGSUP_CLEAR    0x8F00
#define LEGSUP_PIRQ     0x2000

/* Pointers of the schedule */
#define LINK_END        BIT(0)
#define LINK_QH         BIT(1)
#define LINK_DEPTH      BIT(2)      /* go on with this queue instead of the next one */

struct td {
    volatile uint32_t link;
    volatile uint32_t status;
    volatile uint32_t token;
    volatile uint32_t buffer;
} __aligned(16);

#define TD_LENGTH(s)    (((s) + 1) & 0x7FF)
#define TD_BITSTUFF     BIT(17)
#define TD_TIMEOUT      BIT(18)
#define TD_NAK          BIT(19)
#define TD_BABBLE       BIT(20)
#define TD_BUFFER       BIT(21)
#define TD_STALLED      BIT(22)
#define TD_ERRORS       (TD_BITSTUFF | TD_TIMEOUT | TD_BABBLE | TD_BUFFER | TD_STALLED)
#define TD_ACTIVE       BIT(23)
#define TD_IOC          BIT(24)
#define TD_LOW_SPEED    BIT(26)
#define TD_3_ERRORS     (3u << 27)
#define TD_SHORT        BIT(29)     /* stop the queue if less than expected comes */

#define PID_IN          0x69
#define PID_OUT         0xE1
#define PID_SETUP       0x2D

struct qh {
    volatile uint32_t next;
    volatile uint32_t element;
    uint32_t unused[2];
} __aligned(16);

#define FRAMES          1024
#define LEVELS          8           /* 1, 2, 4... 128 ms */
/* Of a control transfer: 4096 bytes, eight at a time, and the two ends. Bulk ones go in pieces */
#define TDS_MAX         (USB_CONTROL_MAX / 8 + 2)

struct uhci_pipe {
    struct qh qh;
    struct td td;
    struct uhci_pipe *next;
    struct usb_pipe *pipe;
    struct qh *level;
    int toggle;
    int stopped;
};

/* Transfers made of a list of TDs, one at a time */
struct uhci_queue {
    struct qh *qh;
    struct td *tds;
    struct usb_request setup;
    int control;                    /* the last TD is the last stage, also after a short packet */
    volatile int done;
    int last;                       /* TD at the end; -1: nothing is under way */
};

struct uhci {
    struct usb_hc hc;
    uint16_t io;
    uint32_t *frames;
    /* Queues that are always there: one for each interval, each followed by that of the
       next shorter one; after the first, which is in every frame, those of the thread and the
       polled ones */
    struct qh *skeleton;
    struct uhci_queue queues[2];
    struct uhci_pipe *pipes;
};

#define UHCI(HC)        ((struct uhci *) (HC))

static int port_reg(int port)
{
    return PORTSC1 + 2 * (port - 1);
}

static void port_write(struct uhci *u, int port, uint16_t set, uint16_t clear)
{
    uint16_t v = inw((uint16_t) (u->io + port_reg(port)));

    v = (uint16_t) ((v & ~(PORT_CSC | PORT_PEC | clear)) | set);
    outw((uint16_t) (u->io + port_reg(port)), v);
}

static int uhci_port_status(struct usb_hc *hc, int port)
{
    struct uhci *u = UHCI(hc);
    uint16_t v = inw((uint16_t) (u->io + port_reg(port)));

    if (v & PORT_CSC)
        port_write(u, port, PORT_CSC, 0);

    return (v & PORT_CCS ? PORT_CONNECTED : 0) | (v & PORT_CSC ? PORT_CHANGED : 0);
}

static int uhci_port_reset(struct usb_hc *hc, int port)
{
    struct uhci *u = UHCI(hc);
    uint16_t v;

    port_write(u, port, PORT_PR, 0);
    usb_msleep(50);
    port_write(u, port, 0, PORT_PR);
    for (int i = 0; i < 10; i++) {
        for (int k = 0; k < 20; k++)
            io_delay();
        v = inw((uint16_t) (u->io + port_reg(port)));
        if (!(v & PORT_CCS))
            return -EIO;
        if (v & PORT_PE)
            return v & PORT_LOW_SPEED ? USB_LOW : USB_FULL;
        /* The changes that the reset made stop the port from being enabled */
        port_write(u, port, PORT_PE | (v & (PORT_CSC | PORT_PEC)), 0);
        usb_msleep(10);
    }

    return -ETIMEDOUT;
}

/* ---- transfers ---- */

static void fill_td(struct td *td, const struct usb_dev *dev, uint8_t pid, uint8_t ep, int toggle, uint32_t buf,
                    size_t len, uint32_t flags)
{
    td->token = pid | (uint32_t) dev->address << 8 | (uint32_t) ep << 15 | (uint32_t) toggle << 19 |
                (((uint32_t) len - 1) & 0x7FF) << 21;
    td->buffer = buf;
    td->status = TD_ACTIVE | TD_3_ERRORS | flags | (dev->speed == USB_LOW ? TD_LOW_SPEED : 0);
}

static int td_error(uint32_t status)
{
    return status & TD_STALLED && !(status & (TD_BABBLE | TD_TIMEOUT | TD_BUFFER | TD_BITSTUFF)) ? -EPIPE : -EIO;
}

/* Has the controller do the TDs from 0 to last: 0 or -ETIMEDOUT */
static int run(struct uhci *u, struct uhci_queue *q, int last, unsigned ms, int polled)
{
    int r;

    for (int i = 0; i < last; i++)
        q->tds[i].link = virt_to_phys(&q->tds[i + 1]) | LINK_DEPTH;
    q->tds[last].link = LINK_END;
    q->done = 0;
    q->last = last;
    q->qh->element = virt_to_phys(&q->tds[0]);
    r = usb_wait(&u->hc, &q->done, ms, polled);
    q->last = -1;
    q->qh->element = LINK_END;
    /* It may be in the middle of the last one */
    if (r)
        usb_pause(2, polled);

    return r;
}

static int uhci_control(struct usb_dev *dev, const struct usb_request *req, void *buf, int polled)
{
    struct uhci *u = UHCI(dev->hc);
    struct uhci_queue *q = &u->queues[polled];
    int in = req->type & USB_IN, n = 1, r;
    size_t len = req->length, done = 0;

    q->setup = *req;
    q->control = 1;
    fill_td(&q->tds[0], dev, PID_SETUP, 0, 0, virt_to_phys(&q->setup), sizeof(q->setup), 0);
    for (size_t at = 0; at < len; n++) {
        size_t chunk = MIN(len - at, (size_t) dev->mps0);

        fill_td(&q->tds[n], dev, in ? PID_IN : PID_OUT, 0, n & 1, virt_to_phys(buf) + at, chunk, in ? TD_SHORT : 0);
        at += chunk;
    }
    fill_td(&q->tds[n], dev, in && len > 0 ? PID_OUT : PID_IN, 0, 1, 0, 0, TD_IOC);
    r = run(u, q, n, 1000, polled);
    for (int i = 0; i <= n; i++) {
        uint32_t s = q->tds[i].status;

        if (s & TD_ACTIVE) {
            /* What follows a short packet was skipped on purpose */
            if (r)
                return r;
            continue;
        }
        if (s & TD_ERRORS)
            return td_error(s);
        if (i > 0 && i < n)
            done += TD_LENGTH(s);
    }

    return (int) done;
}

static int uhci_bulk(struct usb_bulk *bulk, void *buf, size_t len, unsigned ms)
{
    struct uhci *u = UHCI(bulk->dev->hc);
    struct uhci_queue *q = &u->queues[1];
    int in = bulk->address & USB_IN;
    size_t done = 0;

    q->control = 0;
    while (done < len) {
        size_t at = done;
        int n = 0, r;

        for (; at < len && n < TDS_MAX; n++) {
            size_t chunk = MIN(len - at, (size_t) bulk->mps);

            fill_td(&q->tds[n], bulk->dev, in ? PID_IN : PID_OUT, bulk->address & 0x0F, bulk->toggle ^ (n & 1),
                    virt_to_phys(buf) + at, chunk, in ? TD_SHORT : 0);
            at += chunk;
        }
        q->tds[n - 1].status |= TD_IOC;
        r = run(u, q, n - 1, ms, 1);
        for (int i = 0; i < n; i++) {
            uint32_t s = q->tds[i].status;

            if (s & TD_ACTIVE)
                return r ? r : (int) done;      /* after a short packet */
            if (s & TD_ERRORS)
                return td_error(s);
            bulk->toggle ^= 1;
            done += TD_LENGTH(s);
        }
        if (done < at)
            break;
    }

    return (int) done;
}

/* Whether the transfer has come to an end */
static void check_queue(struct uhci *u, struct uhci_queue *q)
{
    if (q->last < 0 || q->done)
        return;
    for (int i = 0; i <= q->last; i++) {
        uint32_t s = q->tds[i].status;

        if (s & TD_ACTIVE)
            return;
        if (s & TD_ERRORS)
            break;
        if (TD_LENGTH(s) >= TD_LENGTH(q->tds[i].token >> 21))
            continue;
        /* A short packet, all there was: the queue has stopped here */
        if (!q->control)
            break;
        if (i > 0 && i < q->last) {
            /* On to the last stage */
            if (q->tds[q->last].status & TD_ACTIVE) {
                if ((q->qh->element & ~0xFu) != virt_to_phys(&q->tds[q->last]))
                    q->qh->element = virt_to_phys(&q->tds[q->last]);
                return;
            }
            break;
        }
    }
    q->done = 1;
    wake_up(&u->hc.wait);
}

static void arm(struct uhci_pipe *p)
{
    struct usb_pipe *pipe = p->pipe;

    fill_td(&p->td, pipe->dev, PID_IN, pipe->endpoint, p->toggle, virt_to_phys(pipe->buf), pipe->mps, TD_IOC);
    p->td.link = LINK_END;
    p->qh.element = virt_to_phys(&p->td);
}

static int uhci_pipe_open(struct usb_pipe *pipe)
{
    struct uhci *u = UHCI(pipe->dev->hc);
    struct uhci_pipe *p = aligned_kalloc(16, sizeof(*p));
    unsigned interval = usb_interval(pipe, 1u << (LEVELS - 1)), level = 0;
    uint32_t flags;

    if (p == NULL)
        return -ENOMEM;
    memset(p, 0, sizeof(*p));
    while ((1u << level) < interval)
        level++;
    p->pipe = pipe;
    p->level = &u->skeleton[level];
    pipe->hcpriv = p;
    arm(p);
    flags = irq_save();
    p->next = u->pipes;
    u->pipes = p;
    p->qh.next = p->level->next;
    p->level->next = virt_to_phys(&p->qh) | LINK_QH;
    irq_restore(flags);

    return 0;
}

static void uhci_pipe_close(struct usb_pipe *pipe)
{
    struct uhci *u = UHCI(pipe->dev->hc);
    struct uhci_pipe *p = pipe->hcpriv, **link;
    uint32_t flags = irq_save();
    struct qh *qh;

    for (link = &u->pipes; *link != p; link = &(*link)->next)
        ;
    *link = p->next;
    for (qh = p->level; (qh->next & ~0xFu) != virt_to_phys(&p->qh); qh = phys_to_virt(qh->next & ~0xFu))
        ;
    qh->next = p->qh.next;
    irq_restore(flags);
    /* The controller leaves it by the end of the frame */
    usb_msleep(2);
    kfree(p);
}

static void uhci_irq(struct usb_hc *hc)
{
    struct uhci *u = UHCI(hc);
    uint16_t status = inw(u->io + USBSTS);

    if (!(status & STS_ALL) || status == 0xFFFF)
        return;
    outw(u->io + USBSTS, status & STS_ALL);
    if (status & 0x18)
        printk("usb%d: controller error %x\n", hc->number, status);
    check_queue(u, &u->queues[0]);
    check_queue(u, &u->queues[1]);
    for (struct uhci_pipe *p = u->pipes; p != NULL; p = p->next) {
        uint32_t s = p->td.status;
        int go_on;

        if (p->stopped || (s & TD_ACTIVE))
            continue;
        if (s & TD_ERRORS) {
            go_on = usb_pipe_done(p->pipe, td_error(s));
        } else {
            p->toggle ^= 1;
            go_on = usb_pipe_done(p->pipe, (int) TD_LENGTH(s));
        }
        if (go_on)
            arm(p);
        else
            p->stopped = 1;
    }
}

static const struct usb_hc_ops uhci_ops = {
    .name = "UHCI",
    .port_status = uhci_port_status,
    .port_reset = uhci_port_reset,
    .control = uhci_control,
    .pipe_open = uhci_pipe_open,
    .pipe_close = uhci_pipe_close,
    .bulk = uhci_bulk,
    .irq = uhci_irq,
};

static int setup(struct uhci *u)
{
    uintptr_t frames = pmm_alloc_zero();

    u->skeleton = aligned_kalloc(16, (LEVELS + 2) * sizeof(struct qh));
    if (frames == 0 || u->skeleton == NULL)
        return -ENOMEM;
    u->frames = phys_to_virt(frames);
    for (int i = 0; i < LEVELS + 2; i++) {
        struct qh *next = i == 0 ? &u->skeleton[LEVELS] : i < LEVELS ? &u->skeleton[i - 1] : &u->skeleton[i + 1];

        u->skeleton[i].element = LINK_END;
        u->skeleton[i].next = i == LEVELS + 1 ? LINK_END : virt_to_phys(next) | LINK_QH;
    }
    for (int i = 0; i < 2; i++) {
        u->queues[i].qh = &u->skeleton[LEVELS + i];
        u->queues[i].last = -1;
        u->queues[i].tds = aligned_kalloc(16, TDS_MAX * sizeof(struct td));
        if (u->queues[i].tds == NULL)
            return -ENOMEM;
    }
    for (unsigned i = 0; i < FRAMES; i++) {
        int level = 0;

        /* Frame i has everything whose interval divides i */
        while (level + 1 < LEVELS && (i & (1u << level)) == 0)
            level++;
        u->frames[i] = virt_to_phys(&u->skeleton[level]) | LINK_QH;
    }

    return 0;
}

void uhci_attach(const struct pci_func *f)
{
    uint32_t bar = pci_func_read(f, BAR4_OFFSET);
    struct uhci *u = kcalloc(1, sizeof(*u));

    if (u == NULL || !(bar & 1) || (bar & 0xFFE0) == 0 || setup(u)) {
        printk("uhci: can't use the controller at %02x:%02x.%d\n", f->bus, f->device, f->function);
        return;
    }
    u->io = (uint16_t) (bar & 0xFFE0);
    u->hc.ops = &uhci_ops;
    u->hc.pci = *f;
    u->hc.poll_ports = 1;
    pci_func_write_word(f, PCI_COMMAND, (uint16_t) (pci_func_read(f, PCI_COMMAND) | PCI_CMD_IO | PCI_CMD_MASTER));

    pci_func_write_word(f, LEGSUP, LEGSUP_CLEAR);
    outw(u->io + USBINTR, 0);
    outw(u->io + USBCMD, CMD_HCRESET);
    for (int i = 0; i < 1000 && (inw(u->io + USBCMD) & CMD_HCRESET); i++)
        io_delay();
    /* The registers say how many ports there are by not being there: a bit is always set */
    while (u->hc.nports < 8 && (inw((uint16_t) (u->io + port_reg(u->hc.nports + 1))) & PORT_ALWAYS_1) &&
           inw((uint16_t) (u->io + port_reg(u->hc.nports + 1))) != 0xFFFF)
        u->hc.nports++;

    outl(u->io + FRBASEADD, virt_to_phys(u->frames));
    outw(u->io + FRNUM, 0);
    outw(u->io + USBSTS, STS_ALL);
    outw(u->io + USBCMD, CMD_RUN | CMD_CONFIGURED | CMD_MAXP64);
    outw(u->io + USBINTR, INTR_ALL);
    pci_func_write_word(f, LEGSUP, LEGSUP_PIRQ);
    usb_register(&u->hc);
}
