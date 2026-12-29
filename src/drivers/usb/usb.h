#ifndef DRIVERS_USB_H
#define DRIVERS_USB_H

#include <include/def.h>
#include <drivers/pci.h>
#include <proc/proc.h>

/*
 * USB (doc/usb.md). usb.c finds the devices on the ports of the controllers and
 * of the hubs, and gives their interfaces to the drivers (struct usb_driver);
 * the drivers of the controllers (struct usb_hc_ops) move the data.
 *
 * Everything that waits runs in one kernel thread, "usb": probing, removing and
 * control transfers. Data comes from interrupt endpoints, through a callback
 * called by the interrupt handler.
 *
 * Disks are the exception: filesystems don't sleep, so what they need (bulk
 * transfers, and the requests that get an endpoint out of an error) is "polled":
 * it runs in whoever asks for it, which waits in a loop. It may come between
 * two sleeps of the thread, so the controllers keep its state apart.
 */

#define USB_PORTS_MAX       64      /* of a controller; hubs have at most 15 */
#define USB_HUB_PORTS_MAX   15
#define USB_IFACES_MAX      8
#define USB_DEPTH_MAX       6       /* a hub on a root port is at 1 */
#define USB_CONTROL_MAX     4096    /* bytes of data in a control transfer */
#define USB_BULK_MAX        65536   /* and in a bulk one */

enum usb_speed { USB_LOW, USB_FULL, USB_HIGH, USB_SUPER };

struct usb_request {
    uint8_t type;
    uint8_t request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} __packed;

/* Request types */
#define USB_IN              0x80
#define USB_CLASS           0x20
#define USB_INTERFACE       0x01
#define USB_ENDPOINT        0x02
#define USB_OTHER           0x03    /* a port of a hub */

/* Standard requests */
#define USB_GET_STATUS      0
#define USB_CLEAR_FEATURE   1
#define USB_SET_FEATURE     3
#define USB_SET_ADDRESS     5
#define USB_GET_DESCRIPTOR  6
#define USB_SET_CONFIG      9
#define USB_SET_INTERFACE   11

#define USB_DESC_DEVICE     1
#define USB_DESC_CONFIG     2
#define USB_DESC_STRING     3
#define USB_DESC_INTERFACE  4
#define USB_DESC_ENDPOINT   5
#define USB_DESC_COMPANION  0x30    /* of an endpoint, super speed */

#define USB_CLASS_HID       0x03
#define USB_CLASS_STORAGE   0x08
#define USB_CLASS_HUB       0x09

struct usb_device_desc {
    uint8_t length, type;
    uint16_t usb;
    uint8_t class, subclass, protocol;
    uint8_t mps0;
    uint16_t vendor, product, version;
    uint8_t manufacturer_str, product_str, serial_str;
    uint8_t configs;
} __packed;

struct usb_endpoint_desc {
    uint8_t length, type;
    uint8_t address;
    uint8_t attributes;
    uint16_t mps;
    uint8_t interval;
} __packed;

struct usb_dev;
struct usb_hc;

struct usb_interface {
    uint8_t number, alternate, class, subclass, protocol;
    /* The descriptors that follow that of the interface, up to the next one */
    const uint8_t *desc;
    size_t len;
};

/*
 * An interrupt IN endpoint, asked for a packet every now and then. done is
 * called for each one with its length, or with -ENODEV if the device doesn't
 * answer anymore: then nothing else comes. From the interrupt handler,
 * interrupts disabled.
 */
struct usb_pipe {
    struct usb_dev *dev;
    uint8_t endpoint;           /* number, without USB_IN */
    uint8_t interval;           /* bInterval: see usb_interval */
    uint16_t mps;
    uint8_t *buf;               /* mps bytes, in one page */
    void (*done)(struct usb_pipe *, int len);
    void *arg;
    void *hcpriv;               /* of the controller */

    /* Kept by usb.c */
    struct usb_pipe *next;
    int errors;                 /* one after the other */
    int restarts;
    int open;
    volatile int halted;        /* by the device: the thread will start it again */
};

/* A bulk endpoint. Whoever has it transfers something now and then */
struct usb_bulk {
    struct usb_dev *dev;
    uint8_t address;            /* with USB_IN */
    uint8_t burst;              /* packets one after the other, less one: super speed */
    uint16_t mps;
    int toggle;                 /* of the next packet, for controllers that don't remember it */
};

struct usb_driver {
    const char *name;
    /* 0 if it takes the interface. *priv is given back to remove */
    int (*probe)(struct usb_dev *, const struct usb_interface *, void **priv);
    void (*remove)(struct usb_dev *, void *priv);
};

struct usb_dev {
    struct usb_hc *hc;
    struct usb_dev *hub;        /* NULL on a root port */
    uint8_t port;               /* of the hub, or of the controller */
    uint8_t root_port;
    uint8_t depth;              /* hubs on the way */
    uint32_t route;             /* their ports, four bits each */
    /* High speed hub that speaks to this low or full speed device, or NULL */
    struct usb_dev *tt_hub;
    uint8_t tt_port;

    uint8_t address;
    enum usb_speed speed;
    uint16_t mps0;
    struct usb_device_desc desc;
    uint8_t *config;            /* configuration descriptor and what follows it */
    size_t config_len;
    char name[48];

    struct {
        const struct usb_driver *driver;
        void *priv;
    } ifaces[USB_IFACES_MAX];
    int nifaces;

    struct usb_dev **children;  /* of a hub, by port - 1 */
    int nports;
    volatile int gone;          /* nothing answers anymore */
    void *hcpriv;
};

/* Ports are numbered from 1. All but irq are called by the thread and may sleep */
struct usb_hc_ops {
    const char *name;
    /* PORT_*, forgetting that it had changed */
    int (*port_status)(struct usb_hc *, int port);
    /* Resets the device and enables the port: its speed, or -errno. -ENODEV: another
       controller has to deal with it */
    int (*port_reset)(struct usb_hc *, int port);
    /* Those that the controller has to know of, may be NULL */
    int (*set_address)(struct usb_dev *);   /* instead of a SET_ADDRESS sent by usb.c */
    int (*set_mps0)(struct usb_dev *);
    int (*set_hub)(struct usb_dev *, int nports, int think_time);
    void (*release)(struct usb_dev *);
    /* Bytes of data transferred or -errno: -EPIPE if refused. buf doesn't cross a page */
    int (*control)(struct usb_dev *, const struct usb_request *, void *buf, int polled);
    int (*pipe_open)(struct usb_pipe *);
    void (*pipe_close)(struct usb_pipe *);
    /* For controllers that have to know of the endpoint, may be NULL */
    int (*bulk_open)(struct usb_bulk *);
    /* Always polled. Bytes transferred, fewer if the device sends a short packet, or -errno. buf is
       contiguous in physical memory, at most USB_BULK_MAX bytes */
    int (*bulk)(struct usb_bulk *, void *buf, size_t len, unsigned ms);
    /* The device starts again from its first packet; polled. May be NULL */
    int (*bulk_reset)(struct usb_bulk *);
    void (*irq)(struct usb_hc *);
};

#define PORT_CONNECTED  1
#define PORT_CHANGED    2

struct usb_hc {
    const struct usb_hc_ops *ops;
    struct usb_hc *next;
    int number;
    int nports;
    int poll_ports;             /* no interrupt tells when something is plugged in */
    struct pci_func pci;
    int irq;                    /* 0: none, irq is called at every tick */
    uint32_t addresses[4];      /* bitmap of those in use */
    struct usb_dev *devs[USB_PORTS_MAX];
    struct wait_queue wait;     /* for the end of a transfer */
};

/* ---- for the drivers of devices ---- */

/* Sends a control request: bytes transferred or -errno. In the thread */
int usb_control(struct usb_dev *, uint8_t type, uint8_t request, uint16_t value, uint16_t index, void *buf,
                size_t len);
/* A request without data, polled */
int usb_control_polled(struct usb_dev *, uint8_t type, uint8_t request, uint16_t value, uint16_t index);
/* The first bulk endpoint of the interface in that direction (USB_IN or 0): 0 or -errno. In the thread */
int usb_bulk_open(struct usb_dev *, const struct usb_interface *, uint8_t direction, struct usb_bulk *);
/* As in usb_hc_ops */
int usb_bulk(struct usb_bulk *, void *buf, size_t len, unsigned ms);
/* After an error: both sides start again */
int usb_bulk_clear(struct usb_bulk *);
/* The next descriptor of that type among those of the interface, after prev (NULL: the first) */
const uint8_t *usb_find_desc(const struct usb_interface *, uint8_t type, const uint8_t *prev);
/* Opens the first interrupt IN endpoint of the interface: NULL if there is none */
struct usb_pipe *usb_pipe_open(struct usb_dev *, const struct usb_interface *,
                               void (*done)(struct usb_pipe *, int len), void *arg);
void usb_pipe_close(struct usb_pipe *);
/* Has the thread look at the ports, and call hub_work and hid_work. From anywhere */
void usb_kick(void);
/* Sleeps, in the thread */
void usb_msleep(unsigned ms);
/* What a port of a hub (NULL: root port) has now in front of it: connected, or changed meanwhile.
   *slot is the device that was there */
void usb_port_event(struct usb_hc *, struct usb_dev *hub, int port, int status, struct usb_dev **slot);
void usb_remove(struct usb_dev *);

extern const struct usb_driver hub_driver, hid_driver, storage_driver;
/* Things that their interrupt handlers left to the thread */
void hub_work(void);
void hid_work(void);

/* ---- for the drivers of controllers ---- */

void usb_register(struct usb_hc *);
/* Until *done, which irq sets before wake_up(&hc->wait): 0, or -ETIMEDOUT. Sleeps, or calls irq over
   and over if polled */
int usb_wait(struct usb_hc *, volatile int *done, unsigned ms, int polled);
/* usb_msleep, or a loop */
void usb_pause(unsigned ms, int polled);
/* Milliseconds between two packets of a pipe: a power of two, at most max */
unsigned usb_interval(const struct usb_pipe *, unsigned max);
/* A packet, or an error (-EPIPE: refused by the device). 0 if the pipe must not go on */
int usb_pipe_done(struct usb_pipe *, int len);
/* The registers in a memory BAR; NULL if they are out of reach */
volatile uint8_t *usb_map(const struct pci_func *, size_t size);

void uhci_attach(const struct pci_func *);
void ohci_attach(const struct pci_func *);
void ehci_attach(const struct pci_func *);
void xhci_attach(const struct pci_func *);

/* ---- for the rest of the kernel ---- */

/* Finds the controllers. Before the first process, interrupts disabled */
void usb_init(void);
/* Whether there are controllers */
int usb_present(void);
/* Calls fn for each device, in the order they are in the tree */
void usb_for_each(void (*fn)(struct usb_dev *, void *), void *arg);

#endif
