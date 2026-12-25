/*
 * Intel 8254x driver, with legacy descriptors and one interrupt per batch
 * of received frames. Frames are copied between packet buffers and the DMA
 * buffers of the rings, which are allocated once: the card never touches
 * other memory.
 *
 * Registers and descriptors: PCI/PCI-X Family of Gigabit Ethernet
 * Controllers Software Developer's Manual (317453).
 */

#include <drivers/e1000.h>
#include <drivers/pci.h>
#include <net/net.h>
#include <net/netif.h>
#include <arch/idt.h>
#include <include/asm.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define E1000_VENDOR    0x8086
#define MMIO_SIZE       0x20000

/* Registers */
#define CTRL            0x0000
#define STATUS          0x0008
#define ICR             0x00C0
#define IMS             0x00D0
#define IMC             0x00D8
#define RCTL            0x0100
#define TCTL            0x0400
#define TIPG            0x0410
#define RDBAL           0x2800
#define RDBAH           0x2804
#define RDLEN           0x2808
#define RDH             0x2810
#define RDT             0x2818
#define TDBAL           0x3800
#define TDBAH           0x3804
#define TDLEN           0x3808
#define TDH             0x3810
#define TDT             0x3818
#define MTA             0x5200          /* 128 words */
#define RAL0            0x5400
#define RAH0            0x5404

#define CTRL_ASDE       0x00000020
#define CTRL_SLU        0x00000040      /* set link up */
#define CTRL_RST        0x04000000
#define STATUS_LU       0x00000002
#define INT_LSC         0x00000004      /* link status change */
#define INT_RXDMT0      0x00000010      /* few receive descriptors left */
#define INT_RXO         0x00000040      /* receive overrun */
#define INT_RXT0        0x00000080      /* frames received */
#define RCTL_EN         0x00000002
#define RCTL_BAM        0x00008000      /* accept broadcast; 2048 byte buffers */
#define RCTL_SECRC      0x04000000      /* strip the CRC */
#define TCTL_EN         0x00000002
#define TCTL_PSP        0x00000008      /* pad short frames */
#define TCTL_CT(n)      ((n) << 4)
#define TCTL_COLD(n)    ((n) << 12)
#define RAH_AV          0x80000000u

#define RXD_DD          0x01
#define RXD_EOP         0x02
#define TXD_EOP         0x01
#define TXD_IFCS        0x02
#define TXD_RS          0x08
#define TXD_DD          0x01

/* PCI command register */
#define PCI_COMMAND     0x04
#define PCI_CMD_MEM     0x0002
#define PCI_CMD_MASTER  0x0004

#define RX_DESCS        128             /* multiples of 8 */
#define TX_DESCS        128
#define BUF_SIZE        2048

struct rx_desc {
    uint64_t addr;
    uint16_t len;
    uint16_t sum;
    uint8_t status, errors;
    uint16_t special;
} __packed;

struct tx_desc {
    uint64_t addr;
    uint16_t len;
    uint8_t cso, cmd;
    uint8_t status, css;
    uint16_t special;
} __packed;

struct e1000 {
    struct netif ifp;
    struct e1000 *next;
    volatile uint32_t *regs;
    int irq;
    volatile struct rx_desc *rx;
    volatile struct tx_desc *tx;
    uint8_t *rxbuf, *txbuf;
    unsigned rx_next, tx_next;
};

static const uint16_t device_ids[] = {
    0x100E,                             /* 82540EM, the one of QEMU */
    0x1004, 0x100F, 0x1010, 0x1011,     /* 82543GC, 82545EM, 82546EB */
};

static struct e1000 *cards;

static uint32_t rd(struct e1000 *e, unsigned reg)
{
    return e->regs[reg / 4];
}

static void wr(struct e1000 *e, unsigned reg, uint32_t v)
{
    e->regs[reg / 4] = v;
}

static int e1000_xmit(struct netif *ifp, struct pbuf *p)
{
    struct e1000 *e = ifp->priv;
    volatile struct tx_desc *d = &e->tx[e->tx_next];

    if (!(d->status & TXD_DD) || p->len > BUF_SIZE) {
        /* Ring full: like a full queue on a router, upper layers cope */
        ifp->tx_dropped++;
        pbuf_free(p);
        return -ENOBUFS;
    }
    memcpy(e->txbuf + e->tx_next * BUF_SIZE, p->data, p->len);
    d->len = (uint16_t) p->len;
    d->cso = d->css = 0;
    d->special = 0;
    d->status = 0;
    d->cmd = TXD_EOP | TXD_IFCS | TXD_RS;
    e->tx_next = (e->tx_next + 1) % TX_DESCS;
    __asm__ __volatile__ ("" : : : "memory");
    wr(e, TDT, e->tx_next);
    pbuf_free(p);

    return 0;
}

static void e1000_receive(struct e1000 *e)
{
    /* At most one round of the ring per interrupt */
    for (int i = 0; i < RX_DESCS && (e->rx[e->rx_next].status & RXD_DD); i++) {
        volatile struct rx_desc *d = &e->rx[e->rx_next];
        unsigned cur = e->rx_next;
        struct pbuf *p = NULL;

        if (!(d->status & RXD_EOP) || d->errors || d->len > BUF_SIZE) {
            e->ifp.rx_errors++;
        } else {
            p = pbuf_alloc(d->len);
            if (p != NULL)
                memcpy(p->data, e->rxbuf + cur * BUF_SIZE, d->len);
            else
                e->ifp.rx_dropped++;
        }
        d->status = 0;
        __asm__ __volatile__ ("" : : : "memory");
        wr(e, RDT, cur);
        e->rx_next = (cur + 1) % RX_DESCS;
        if (p != NULL)
            ether_input(&e->ifp, p);
    }
}

static void e1000_irq(struct trapframe *tf)
{
    (void) tf;
    /* Cards may share the line */
    for (struct e1000 *e = cards; e != NULL; e = e->next) {
        uint32_t cause;

        /* Reading the cause lowers the (level triggered) line, but more may arrive meanwhile */
        while ((cause = rd(e, ICR)) & (INT_RXT0 | INT_RXDMT0 | INT_RXO | INT_LSC)) {
            if (cause & INT_LSC) {
                if (rd(e, STATUS) & STATUS_LU)
                    e->ifp.flags |= IFF_RUNNING;
                else
                    e->ifp.flags &= ~(unsigned) IFF_RUNNING;
            }
            e1000_receive(e);
        }
    }
    net_poll();
}

static int setup_rings(struct e1000 *e)
{
    size_t rx_pages = RX_DESCS * BUF_SIZE / PAGE_SIZE, tx_pages = TX_DESCS * BUF_SIZE / PAGE_SIZE;
    uintptr_t descs = pmm_alloc_contig(2), rx = pmm_alloc_contig(rx_pages), tx = pmm_alloc_contig(tx_pages);

    if (descs == 0 || rx == 0 || tx == 0) {
        if (descs)
            pmm_free_contig(descs, 2);
        if (rx)
            pmm_free_contig(rx, rx_pages);
        if (tx)
            pmm_free_contig(tx, tx_pages);
        return -ENOMEM;
    }
    memset(phys_to_virt(descs), 0, 2 * PAGE_SIZE);
    e->rx = phys_to_virt(descs);
    e->tx = phys_to_virt(descs + PAGE_SIZE);
    e->rxbuf = phys_to_virt(rx);
    e->txbuf = phys_to_virt(tx);
    for (unsigned i = 0; i < RX_DESCS; i++)
        e->rx[i].addr = rx + i * BUF_SIZE;
    for (unsigned i = 0; i < TX_DESCS; i++) {
        e->tx[i].addr = tx + i * BUF_SIZE;
        e->tx[i].status = TXD_DD;       /* free */
    }

    wr(e, RDBAL, descs);
    wr(e, RDBAH, 0);
    wr(e, RDLEN, RX_DESCS * sizeof(struct rx_desc));
    wr(e, RDH, 0);
    /* The card owns the descriptors up to the one before the tail */
    wr(e, RDT, RX_DESCS - 1);
    wr(e, TDBAL, descs + PAGE_SIZE);
    wr(e, TDBAH, 0);
    wr(e, TDLEN, TX_DESCS * sizeof(struct tx_desc));
    wr(e, TDH, 0);
    wr(e, TDT, 0);

    return 0;
}

static void read_mac(struct e1000 *e)
{
    uint32_t lo = rd(e, RAL0), hi = rd(e, RAH0);

    for (int i = 0; i < 4; i++)
        e->ifp.hwaddr[i] = (uint8_t) (lo >> (8 * i));
    e->ifp.hwaddr[4] = (uint8_t) hi;
    e->ifp.hwaddr[5] = (uint8_t) (hi >> 8);
    wr(e, RAH0, hi | RAH_AV);
}

static void e1000_attach(uint8_t bus, uint8_t dev)
{
    uint32_t bar = BAR0(bus, dev), cmd;
    const uint8_t *m;
    struct e1000 *e;

    if (bar & 1)
        return;                 /* registers in I/O space: not a card we know */
    e = kcalloc(1, sizeof(*e));
    if (e == NULL)
        return;
    e->irq = REG_BYTE(REG15(bus, dev), INTLINE_OFFSET);
    e->regs = vmm_map_mmio(bar & ~0xFu, MMIO_SIZE);
    if (e->regs == NULL || e->irq == 0 || e->irq >= IRQ_NUM) {
        printk("e1000: %02x:%02x: no registers or interrupt line, ignored\n", bus, dev);
        kfree(e);
        return;
    }
    cmd = REG1(bus, dev) & 0xFFFF;
    pci_config_write_long(bus, dev, 0, PCI_COMMAND, cmd | PCI_CMD_MEM | PCI_CMD_MASTER);

    wr(e, IMC, 0xFFFFFFFFu);
    wr(e, CTRL, rd(e, CTRL) | CTRL_RST);
    for (int i = 0; i < 10000 && (i < 100 || (rd(e, CTRL) & CTRL_RST)); i++)
        io_delay();
    wr(e, IMC, 0xFFFFFFFFu);
    wr(e, CTRL, rd(e, CTRL) | CTRL_SLU | CTRL_ASDE);
    read_mac(e);
    for (unsigned i = 0; i < 128; i++)
        wr(e, MTA + i * 4, 0);
    if (setup_rings(e)) {
        printk("e1000: out of memory\n");
        kfree(e);
        return;
    }

    e->ifp.priv = e;
    e->ifp.flags = IFF_BROADCAST | ((rd(e, STATUS) & STATUS_LU) ? IFF_RUNNING : 0);
    e->ifp.mtu = 1500;
    e->ifp.output = ether_output;
    e->ifp.xmit = e1000_xmit;
    netif_register(&e->ifp, "eth");
    e->next = cards;
    cards = e;

    wr(e, TIPG, 10 | (8 << 10) | (6 << 20));
    wr(e, TCTL, TCTL_EN | TCTL_PSP | TCTL_CT(15) | TCTL_COLD(64));
    wr(e, RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);
    irq_set_handler(e->irq, e1000_irq);
    rd(e, ICR);
    wr(e, IMS, INT_RXT0 | INT_RXDMT0 | INT_RXO | INT_LSC);

    m = e->ifp.hwaddr;
    printk("%s: Intel 8254x, %02x:%02x:%02x:%02x:%02x:%02x, IRQ %d\n", e->ifp.name, m[0], m[1], m[2], m[3],
           m[4], m[5], e->irq);
}

void e1000_init(void)
{
    /* Only function 0 of the devices on the first bus, like the rest of the PCI code */
    for (uint8_t dev = 0; dev < 32; dev++) {
        struct pci_device_info info;

        pci_read_device_info(0, dev, &info);
        if (info.vendor_id != E1000_VENDOR)
            continue;
        for (size_t i = 0; i < ARR_SIZE(device_ids); i++)
            if (info.device_id == device_ids[i])
                e1000_attach(0, dev);
    }
}
