/*
 * EHCI: the USB 2 controller. It only deals with high speed devices: the ports
 * where something slower is plugged in are given to a companion, a UHCI or OHCI
 * controller with the same connectors, or they don't exist because the
 * chipset has a hub inside, which speaks with it on our behalf ("split"
 * transactions).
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

/* Capability registers */
#define HCSPARAMS       0x04
#define HCCPARAMS       0x08
#define HCS_PORTS(v)    ((v) & 0xF)
#define HCC_64BIT       BIT(0)
#define HCC_EECP(v)     (((v) >> 8) & 0xFF)

/* Operational registers, after the first ones */
#define USBCMD          0x00
#define USBSTS          0x04
#define USBINTR         0x08
#define FRINDEX         0x0C
#define CTRLDSSEGMENT   0x10
#define PERIODICBASE    0x14
#define ASYNCADDR       0x18
#define CONFIGFLAG      0x40
#define PORTSC          0x44

#define CMD_RUN         BIT(0)
#define CMD_RESET       BIT(1)
#define CMD_PERIODIC    BIT(4)
#define CMD_ASYNC       BIT(5)
#define CMD_ITC_1       BIT(16)         /* interrupts after a microframe at most */

#define STS_INT         BIT(0)
#define STS_ERROR       BIT(1)
#define STS_PORT        BIT(2)
#define STS_FATAL       BIT(4)
#define STS_WANTED      (STS_INT | STS_ERROR | STS_PORT | STS_FATAL)
#define STS_HALTED      BIT(12)
#define STS_ASYNC       BIT(15)

#define PORT_CCS        BIT(0)
#define PORT_CSC        BIT(1)
#define PORT_PED        BIT(2)
#define PORT_PEDC       BIT(3)
#define PORT_OCC        BIT(5)
#define PORT_CHANGES    (PORT_CSC | PORT_PEDC | PORT_OCC)   /* cleared by writing 1 */
#define PORT_PR         BIT(8)
#define PORT_LINE(v)    (((v) >> 10) & 3)
#define LINE_K          1               /* a low speed device */
#define PORT_PP         BIT(12)
#define PORT_OWNER      BIT(13)

/* PCI registers at EECP */
#define LEGSUP_ID       1
#define LEGSUP_BIOS     BIT(16)
#define LEGSUP_OS       BIT(24)
#define LEGCTL          4

#define LINK_END        BIT(0)
#define LINK_QH         BIT(1)

/* Aligned to 32 bytes, except as part of a queue */
struct qtd {
    volatile uint32_t next;
    volatile uint32_t alternate;        /* after a short packet */
    volatile uint32_t token;
    volatile uint32_t buffer[5];
    volatile uint32_t buffer_high[5];   /* written by controllers that can address 64 bits */
    uint32_t pad[3];
};

#define QTD_PING        BIT(0)
#define QTD_SPLIT       BIT(1)
#define QTD_MISSED      BIT(2)
#define QTD_XACT        BIT(3)
#define QTD_BABBLE      BIT(4)
#define QTD_BUFFER      BIT(5)
#define QTD_HALTED      BIT(6)
#define QTD_ACTIVE      BIT(7)
#define QTD_OUT         (0u << 8)
#define QTD_IN          (1u << 8)
#define QTD_SETUP       (2u << 8)
#define QTD_3_ERRORS    (3u << 10)
#define QTD_IOC         BIT(15)
#define QTD_LEFT(t)     (((t) >> 16) & 0x7FFF)
#define QTD_TOGGLE      0x80000000u

struct qh {
    volatile uint32_t next;
    volatile uint32_t endpoint;
    volatile uint32_t split;
    volatile uint32_t current;
    struct qtd overlay;                 /* what it is doing */
} __aligned(32);

#define QH_TOGGLE_QTD   BIT(14)         /* data toggle from the qtds, not from the queue */
#define QH_HEAD         BIT(15)
#define QH_CONTROL      BIT(27)         /* control endpoint, not high speed */
#define QH_MULT_1       (1u << 30)

#define FRAMES          1024
#define LEVELS          8               /* 1, 2, 4... 128 ms */

struct ehci_pipe {
    struct qh qh;
    struct qtd qtd __aligned(32);
    struct ehci_pipe *next;
    struct usb_pipe *pipe;
    struct qh *level;
    int stopped;
};

/* Of a bulk transfer: 16 KiB each, whatever page they start in, and one that stops the queue */
#define QTD_BYTES       16384u
#define QTDS_MAX        (USB_BULK_MAX / QTD_BYTES + 1)

/* Transfers of the asynchronous list, one at a time */
struct ehci_queue {
    struct qh *qh;
    struct qtd *qtds;
    struct usb_request setup;
    int control;
    volatile int done;
    int last;                           /* -1: nothing is under way */
};

struct ehci {
    struct usb_hc hc;
    volatile uint8_t *regs;             /* operational */
    uint32_t *frames;
    struct qh *skeleton;                /* as in uhci.c, by interval */
    /* Of the thread and polled. The controller only goes through their list during transfers */
    struct ehci_queue queues[2];
    struct ehci_pipe *pipes;
};

#define EHCI(HC)        ((struct ehci *) (HC))

static uint32_t rd(struct ehci *e, unsigned reg)
{
    return *(volatile uint32_t *) (e->regs + reg);
}

static void wr(struct ehci *e, unsigned reg, uint32_t v)
{
    *(volatile uint32_t *) (e->regs + reg) = v;
}

static unsigned port_reg(int port)
{
    return PORTSC + 4 * ((unsigned) port - 1);
}

static void port_write(struct ehci *e, int port, uint32_t set, uint32_t clear)
{
    wr(e, port_reg(port), (rd(e, port_reg(port)) & ~(uint32_t) (PORT_CHANGES | clear)) | set);
}

static int ehci_port_status(struct usb_hc *hc, int port)
{
    struct ehci *e = EHCI(hc);
    uint32_t v = rd(e, port_reg(port));

    if (v & PORT_CHANGES)
        port_write(e, port, v & PORT_CHANGES, 0);
    if (v & PORT_OWNER)
        return 0;

    return (v & PORT_CCS ? PORT_CONNECTED : 0) | (v & PORT_CSC ? PORT_CHANGED : 0);
}

static int ehci_port_reset(struct usb_hc *hc, int port)
{
    struct ehci *e = EHCI(hc);
    uint32_t v = rd(e, port_reg(port));

    if (PORT_LINE(v) != LINE_K) {
        port_write(e, port, PORT_PR, PORT_PED);
        usb_msleep(50);
        port_write(e, port, 0, PORT_PR);
        for (int i = 0; i < 5; i++) {
            usb_msleep(2);
            v = rd(e, port_reg(port));
            if (!(v & PORT_PR))
                break;
        }
        if (!(v & PORT_CCS))
            return -EIO;
        if (v & PORT_PED)
            return USB_HIGH;
    }
    /* It isn't a high speed device. The port comes back when it is unplugged */
    port_write(e, port, PORT_OWNER, 0);
    usb_kick();

    return -ENODEV;
}

/* ---- transfers ---- */

static void fill_qtd(struct qtd *q, uint32_t token, uint32_t buf, size_t len, const struct qtd *next)
{
    memset(q, 0, sizeof(*q));
    q->next = next != NULL ? virt_to_phys(next) : LINK_END;
    q->alternate = LINK_END;
    q->buffer[0] = buf;
    /* The pages that follow */
    for (uint32_t i = 1; i < 5; i++)
        q->buffer[i] = (buf & ~0xFFFu) + i * PAGE_SIZE;
    q->token = QTD_ACTIVE | QTD_3_ERRORS | (uint32_t) len << 16 | token;
}

static void fill_qh(struct qh *qh, const struct usb_dev *dev, unsigned ep, unsigned mps, uint32_t flags)
{
    static const uint32_t speeds[] = { [USB_LOW] = 1u << 12, [USB_FULL] = 0, [USB_HIGH] = 2u << 12 };

    qh->endpoint = dev->address | ep << 8 | speeds[dev->speed] | mps << 16 | flags;
    qh->split = QH_MULT_1;
    if (dev->speed != USB_HIGH && dev->tt_hub != NULL)
        qh->split |= (uint32_t) dev->tt_hub->address << 16 | (uint32_t) dev->tt_port << 23;
    qh->overlay.next = qh->overlay.alternate = LINK_END;
    qh->overlay.token = 0;
}

static int qtd_error(uint32_t token)
{
    return token & (QTD_BABBLE | QTD_BUFFER | QTD_XACT) ? -EIO : -EPIPE;
}

static void async_schedule(struct ehci *e, int on)
{
    uint32_t cmd = rd(e, USBCMD);

    wr(e, USBCMD, on ? cmd | CMD_ASYNC : cmd & ~(uint32_t) CMD_ASYNC);
    /* Within a frame */
    for (int i = 0; i < 20000 && !(rd(e, USBSTS) & STS_ASYNC) != !on; i++)
        io_delay();
}

/* Has the controller do the qtds from 0 to last, with an endpoint: 0 or -ETIMEDOUT */
static int run(struct ehci *e, struct ehci_queue *q, const struct usb_dev *dev, unsigned ep, unsigned mps,
               uint32_t flags, int toggle, int last, unsigned ms, int polled)
{
    int r;

    q->done = 0;
    /* A queue can't change while the controller may be reading it, and a control transfer may be under way */
    async_schedule(e, 0);
    fill_qh(q->qh, dev, ep, mps, flags);
    q->qh->overlay.token = toggle ? QTD_TOGGLE : 0;
    q->qh->overlay.next = virt_to_phys(&q->qtds[0]);
    q->last = last;
    async_schedule(e, 1);
    r = usb_wait(&e->hc, &q->done, ms, polled);
    q->last = -1;
    async_schedule(e, 0);
    q->qh->overlay.next = LINK_END;
    if (e->queues[!polled].last >= 0)
        async_schedule(e, 1);

    return r;
}

static int ehci_control(struct usb_dev *dev, const struct usb_request *req, void *buf, int polled)
{
    struct ehci *e = EHCI(dev->hc);
    struct ehci_queue *queue = &e->queues[polled];
    struct qtd *q = queue->qtds, *status;
    int in = req->type & USB_IN, n = 1, r;
    size_t done = 0;

    queue->setup = *req;
    queue->control = 1;
    status = &q[req->length > 0 ? 2 : 1];
    fill_qtd(&q[0], QTD_SETUP, virt_to_phys(&queue->setup), sizeof(queue->setup), &q[1]);
    if (req->length > 0) {
        fill_qtd(&q[1], (in ? QTD_IN : QTD_OUT) | QTD_TOGGLE, virt_to_phys(buf), req->length, status);
        q[1].alternate = virt_to_phys(status);
        n = 2;
    }
    fill_qtd(status, (in && req->length > 0 ? QTD_OUT : QTD_IN) | QTD_TOGGLE | QTD_IOC, 0, 0, NULL);
    r = run(e, queue, dev, 0, dev->mps0,
            QH_TOGGLE_QTD | (polled ? 0 : QH_HEAD) | (dev->speed != USB_HIGH ? QH_CONTROL : 0), 0, n, 1000, polled);
    for (int i = 0; i <= n; i++) {
        uint32_t token = q[i].token;

        if (token & QTD_ACTIVE)
            return r ? r : -EIO;
        if (token & QTD_HALTED)
            return qtd_error(token);
        if (i == 1 && n == 2)
            done = req->length - QTD_LEFT(token);
    }

    return (int) done;
}

static int ehci_bulk(struct usb_bulk *bulk, void *buf, size_t len, unsigned ms)
{
    struct ehci *e = EHCI(bulk->dev->hc);
    struct ehci_queue *queue = &e->queues[1];
    struct qtd *q = queue->qtds, *stop = &q[QTDS_MAX - 1];
    int in = bulk->address & USB_IN, n = 0, r;
    size_t done = 0;

    queue->control = 0;
    /* Where the queue goes after a short packet. It isn't active, so it stays there */
    fill_qtd(stop, 0, 0, 0, NULL);
    stop->token = 0;
    for (size_t at = 0; at < len; n++) {
        size_t chunk = MIN(len - at, (size_t) QTD_BYTES);

        at += chunk;
        fill_qtd(&q[n], (in ? QTD_IN : QTD_OUT) | (at == len ? QTD_IOC : 0), virt_to_phys(buf) + at - chunk, chunk,
                 at < len ? &q[n + 1] : NULL);
        q[n].alternate = virt_to_phys(stop);
    }
    r = run(e, queue, bulk->dev, bulk->address & 0x0F, bulk->mps, 0, bulk->toggle, n - 1, ms, 1);
    bulk->toggle = (queue->qh->overlay.token & QTD_TOGGLE) != 0;
    for (int i = 0; i < n; i++) {
        uint32_t token = q[i].token;

        if (token & QTD_ACTIVE)
            return r ? r : (int) done;
        if (token & QTD_HALTED)
            return qtd_error(token);
        done += MIN(len - i * QTD_BYTES, QTD_BYTES) - QTD_LEFT(token);
    }

    return (int) done;
}

static void check_queue(struct ehci *e, struct ehci_queue *q)
{
    int over = 0;

    if (q->last < 0 || q->done)
        return;
    for (int i = 0; i <= q->last; i++) {
        uint32_t token = q->qtds[i].token;

        over |= (token & QTD_HALTED) || (!q->control && !(token & QTD_ACTIVE) && QTD_LEFT(token) > 0);
    }
    if (over || !(q->qtds[q->last].token & QTD_ACTIVE)) {
        q->done = 1;
        wake_up(&e->hc.wait);
    }
}

static void arm(struct ehci_pipe *p)
{
    fill_qtd(&p->qtd, QTD_IN | QTD_IOC, virt_to_phys(p->pipe->buf), p->pipe->mps, NULL);
    /* After an error; the toggle stays */
    p->qh.overlay.token &= QTD_TOGGLE;
    p->qh.overlay.next = virt_to_phys(&p->qtd);
}

static int ehci_pipe_open(struct usb_pipe *pipe)
{
    struct ehci *e = EHCI(pipe->dev->hc);
    struct ehci_pipe *p = aligned_kalloc(32, sizeof(*p));
    unsigned interval = usb_interval(pipe, 1u << (LEVELS - 1)), level = 0;
    uint32_t flags;

    if (p == NULL)
        return -ENOMEM;
    memset(p, 0, sizeof(*p));
    while ((1u << level) < interval)
        level++;
    p->pipe = pipe;
    p->level = &e->skeleton[level];
    pipe->hcpriv = p;
    fill_qh(&p->qh, pipe->dev, pipe->endpoint, pipe->mps, 0);
    /* In which microframes: the first; the hub is asked for its answer in the third and the two after it */
    p->qh.split |= pipe->dev->speed == USB_HIGH ? 0x01 : 0x1C01;
    arm(p);
    flags = irq_save();
    p->next = e->pipes;
    e->pipes = p;
    p->qh.next = p->level->next;
    p->level->next = virt_to_phys(&p->qh) | LINK_QH;
    irq_restore(flags);

    return 0;
}

static void ehci_pipe_close(struct usb_pipe *pipe)
{
    struct ehci *e = EHCI(pipe->dev->hc);
    struct ehci_pipe *p = pipe->hcpriv, **link;
    uint32_t flags = irq_save();
    struct qh *qh;

    for (link = &e->pipes; *link != p; link = &(*link)->next)
        ;
    *link = p->next;
    for (qh = p->level; (qh->next & ~0x1Fu) != virt_to_phys(&p->qh); qh = phys_to_virt(qh->next & ~0x1Fu))
        ;
    qh->next = p->qh.next;
    irq_restore(flags);
    /* The controller may read a frame or two ahead */
    usb_msleep(4);
    kfree(p);
}

static void ehci_irq(struct usb_hc *hc)
{
    struct ehci *e = EHCI(hc);
    uint32_t status = rd(e, USBSTS);

    if (status == 0xFFFFFFFFu || !(status & STS_WANTED))
        return;
    wr(e, USBSTS, status & STS_WANTED);
    if (status & STS_PORT)
        usb_kick();
    if (status & STS_FATAL)
        printk("usb%d: the controller has stopped\n", hc->number);
    check_queue(e, &e->queues[0]);
    check_queue(e, &e->queues[1]);
    for (struct ehci_pipe *p = e->pipes; p != NULL; p = p->next) {
        uint32_t token = p->qtd.token;

        if (p->stopped || (token & QTD_ACTIVE))
            continue;
        if (usb_pipe_done(p->pipe, token & QTD_HALTED ? qtd_error(token) : (int) (p->pipe->mps - QTD_LEFT(token))))
            arm(p);
        else
            p->stopped = 1;
    }
}

static const struct usb_hc_ops ehci_ops = {
    .name = "EHCI",
    .port_status = ehci_port_status,
    .port_reset = ehci_port_reset,
    .control = ehci_control,
    .pipe_open = ehci_pipe_open,
    .pipe_close = ehci_pipe_close,
    .bulk = ehci_bulk,
    .irq = ehci_irq,
};

static int setup(struct ehci *e)
{
    uintptr_t frames = pmm_alloc_zero();

    e->skeleton = aligned_kalloc(32, (LEVELS + 2) * sizeof(struct qh));
    if (frames == 0 || e->skeleton == NULL)
        return -ENOMEM;
    memset(e->skeleton, 0, (LEVELS + 2) * sizeof(struct qh));
    e->frames = phys_to_virt(frames);
    for (int i = 0; i < LEVELS + 2; i++) {
        struct qh *qh = &e->skeleton[i];

        qh->next = i == 0 ? LINK_END : virt_to_phys(&e->skeleton[i - 1]) | LINK_QH;
        qh->endpoint = 2u << 12;
        qh->split = QH_MULT_1 | 1;
        qh->overlay.next = qh->overlay.alternate = LINK_END;
        qh->overlay.token = QTD_HALTED;
    }
    /* A ring of two */
    for (int i = 0; i < 2; i++) {
        e->queues[i].qh = &e->skeleton[LEVELS + i];
        e->queues[i].qh->next = virt_to_phys(&e->skeleton[LEVELS + !i]) | LINK_QH;
        e->queues[i].last = -1;
        e->queues[i].qtds = aligned_kalloc(32, QTDS_MAX * sizeof(struct qtd));
        if (e->queues[i].qtds == NULL)
            return -ENOMEM;
    }
    e->queues[0].qh->endpoint |= QH_HEAD;
    for (unsigned i = 0; i < FRAMES; i++) {
        int level = 0;

        while (level + 1 < LEVELS && (i & (1u << level)) == 0)
            level++;
        e->frames[i] = virt_to_phys(&e->skeleton[level]) | LINK_QH;
    }

    return 0;
}

/* The BIOS may be using it to make a keyboard look like a PS/2 one */
static void take_over(const struct pci_func *f, uint32_t hcc)
{
    uint8_t at = (uint8_t) HCC_EECP(hcc);

    for (int n = 0; at >= 0x40 && n < 16; n++) {
        uint32_t v = pci_func_read(f, at);

        if ((v & 0xFF) == LEGSUP_ID) {
            pci_func_write(f, at, v | LEGSUP_OS);
            for (int i = 0; i < 500000 && (pci_func_read(f, at) & LEGSUP_BIOS); i++)
                io_delay();
            /* No more SMIs, even if it didn't let it go */
            pci_func_write(f, (uint8_t) (at + LEGCTL), 0);
        }
        at = (uint8_t) (v >> 8);
    }
}

void ehci_attach(const struct pci_func *f)
{
    struct ehci *e = kcalloc(1, sizeof(*e));
    volatile uint8_t *caps = usb_map(f, 4096);
    uint32_t hcs, hcc;

    if (e == NULL || caps == NULL || setup(e)) {
        printk("ehci: can't use the controller at %02x:%02x.%d\n", f->bus, f->device, f->function);
        return;
    }
    e->hc.ops = &ehci_ops;
    e->hc.pci = *f;
    pci_func_write_word(f, PCI_COMMAND, (uint16_t) (pci_func_read(f, PCI_COMMAND) | PCI_CMD_MEM | PCI_CMD_MASTER));
    hcs = *(volatile uint32_t *) (caps + HCSPARAMS);
    hcc = *(volatile uint32_t *) (caps + HCCPARAMS);
    e->regs = caps + *caps;
    e->hc.nports = (int) HCS_PORTS(hcs);
    take_over(f, hcc);

    wr(e, USBCMD, rd(e, USBCMD) & ~(uint32_t) CMD_RUN);
    for (int i = 0; i < 20000 && !(rd(e, USBSTS) & STS_HALTED); i++)
        io_delay();
    wr(e, USBCMD, CMD_RESET);
    for (int i = 0; i < 250000 && (rd(e, USBCMD) & CMD_RESET); i++)
        io_delay();
    if (hcc & HCC_64BIT)
        wr(e, CTRLDSSEGMENT, 0);
    wr(e, PERIODICBASE, virt_to_phys(e->frames));
    wr(e, ASYNCADDR, virt_to_phys(e->queues[0].qh));
    wr(e, USBSTS, 0x3F);
    wr(e, USBCMD, CMD_RUN | CMD_PERIODIC | CMD_ITC_1);
    /* From now on the ports are ours before being of the companions */
    wr(e, CONFIGFLAG, 1);
    for (int port = 1; port <= e->hc.nports; port++)
        port_write(e, port, PORT_PP, 0);
    usb_register(&e->hc);
    wr(e, USBINTR, STS_WANTED);
}
