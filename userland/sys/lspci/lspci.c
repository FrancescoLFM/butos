/*
 * lspci - the devices on the PCI buses, from /proc/pci
 *
 *   lspci [-nv] [-s [BUS:]DEVICE[.FUNCTION]] [-d [VENDOR]:[PRODUCT]]
 *
 * -n: numbers instead of names (twice: both). -v: also board, IRQ and addresses.
 * Names of vendors and products come from /usr/share/misc/pci.ids (https://pci-ids.ucw.cz) if
 * somebody has put it there, else from the few in this file.
 */
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ARR_SIZE(a)     (sizeof(a) / sizeof((a)[0]))
#define PCI_IDS         "/usr/share/misc/pci.ids"
#define ANY             (-1)

struct device {
    unsigned bus, slot, function;
    unsigned class;                 /* class, subclass, interface */
    unsigned vendor, product, revision;
    unsigned board_vendor, board;
    char irq[8];
    unsigned bars[6];
};

/* Subclass ANY: what isn't listed of that class */
static const struct {
    int class, subclass;
    const char *name;
} classes[] = {
    { 0x00, 0x01, "VGA compatible unclassified device" }, { 0x00, ANY, "Unclassified device" },
    { 0x01, 0x00, "SCSI storage controller" }, { 0x01, 0x01, "IDE interface" },
    { 0x01, 0x02, "Floppy disk controller" }, { 0x01, 0x04, "RAID bus controller" },
    { 0x01, 0x05, "ATA controller" }, { 0x01, 0x06, "SATA controller" },
    { 0x01, 0x07, "Serial Attached SCSI controller" }, { 0x01, 0x08, "Non-Volatile memory controller" },
    { 0x01, ANY, "Mass storage controller" },
    { 0x02, 0x00, "Ethernet controller" }, { 0x02, 0x01, "Token ring network controller" },
    { 0x02, 0x07, "Infiniband controller" }, { 0x02, ANY, "Network controller" },
    { 0x03, 0x00, "VGA compatible controller" }, { 0x03, 0x01, "XGA compatible controller" },
    { 0x03, 0x02, "3D controller" }, { 0x03, ANY, "Display controller" },
    { 0x04, 0x00, "Multimedia video controller" }, { 0x04, 0x01, "Multimedia audio controller" },
    { 0x04, 0x03, "Audio device" }, { 0x04, ANY, "Multimedia controller" },
    { 0x05, 0x00, "RAM memory" }, { 0x05, 0x01, "FLASH memory" }, { 0x05, ANY, "Memory controller" },
    { 0x06, 0x00, "Host bridge" }, { 0x06, 0x01, "ISA bridge" }, { 0x06, 0x02, "EISA bridge" },
    { 0x06, 0x04, "PCI bridge" }, { 0x06, 0x05, "PCMCIA bridge" }, { 0x06, 0x07, "CardBus bridge" },
    { 0x06, ANY, "Bridge" },
    { 0x07, 0x00, "Serial controller" }, { 0x07, 0x01, "Parallel controller" }, { 0x07, 0x03, "Modem" },
    { 0x07, ANY, "Communication controller" },
    { 0x08, 0x00, "PIC" }, { 0x08, 0x01, "DMA controller" }, { 0x08, 0x02, "System timer" },
    { 0x08, 0x03, "RTC" }, { 0x08, 0x04, "PCI Hot-plug controller" }, { 0x08, 0x05, "SD Host controller" },
    { 0x08, 0x06, "IOMMU" }, { 0x08, ANY, "System peripheral" },
    { 0x09, 0x00, "Keyboard controller" }, { 0x09, 0x02, "Mouse controller" }, { 0x09, ANY, "Input device controller" },
    { 0x0A, ANY, "Docking station" }, { 0x0B, ANY, "Processor" },
    { 0x0C, 0x00, "FireWire (IEEE 1394)" }, { 0x0C, 0x03, "USB controller" }, { 0x0C, 0x04, "Fibre Channel" },
    { 0x0C, 0x05, "SMBus" }, { 0x0C, ANY, "Serial bus controller" },
    { 0x0D, 0x11, "Bluetooth" }, { 0x0D, ANY, "Wireless controller" },
    { 0x0E, ANY, "Intelligent controller" }, { 0x0F, ANY, "Satellite communications controller" },
    { 0x10, ANY, "Encryption controller" }, { 0x11, ANY, "Signal processing controller" },
    { 0x12, ANY, "Processing accelerators" },
};

static const struct {
    unsigned id;
    const char *name;
} vendors[] = {
    { 0x1000, "Broadcom / LSI" }, { 0x1002, "Advanced Micro Devices, Inc. [AMD/ATI]" }, { 0x1013, "Cirrus Logic" },
    { 0x1022, "Advanced Micro Devices, Inc. [AMD]" }, { 0x102B, "Matrox Electronics Systems Ltd." },
    { 0x1033, "NEC Corporation" }, { 0x1039, "Silicon Integrated Systems [SiS]" }, { 0x104C, "Texas Instruments" },
    { 0x106B, "Apple Inc." }, { 0x10B7, "3Com Corporation" }, { 0x10DE, "NVIDIA Corporation" },
    { 0x10EC, "Realtek Semiconductor Co., Ltd." }, { 0x1106, "VIA Technologies, Inc." },
    { 0x1179, "Toshiba Corporation" }, { 0x1180, "Ricoh Co Ltd" }, { 0x11AB, "Marvell Technology Group Ltd." },
    { 0x1217, "O2 Micro, Inc." }, { 0x1234, "QEMU / Bochs" }, { 0x144D, "Samsung Electronics Co Ltd" },
    { 0x14E4, "Broadcom Inc. and subsidiaries" }, { 0x15AD, "VMware" }, { 0x168C, "Qualcomm Atheros" },
    { 0x17AA, "Lenovo" }, { 0x197B, "JMicron Technology Corp." }, { 0x1AF4, "Red Hat, Inc." },
    { 0x1B21, "ASMedia Technology Inc." }, { 0x1B36, "Red Hat, Inc." }, { 0x1B73, "Fresco Logic" },
    { 0x5333, "S3 Graphics Ltd." }, { 0x80EE, "InnoTek Systemberatung GmbH" }, { 0x8086, "Intel Corporation" },
};

/* What virtual machines have, and the cards butos knows */
static const struct {
    unsigned vendor, id;
    const char *name;
} products[] = {
    { 0x1013, 0x00B8, "GD 5446" }, { 0x10DE, 0x0A3C, "GT216GLM [Quadro FX 880M]" }, { 0x1234, 0x1111, "Standard VGA" },
    { 0x15AD, 0x0405, "SVGA II Adapter" }, { 0x1AF4, 0x1050, "Virtio 1.0 GPU" }, { 0x1B36, 0x000D, "QEMU XHCI Host Controller" },
    { 0x8086, 0x100E, "82540EM Gigabit Ethernet Controller" },
    { 0x8086, 0x1237, "440FX - 82441FX PMC [Natoma]" }, { 0x8086, 0x2918, "82801IB (ICH9) LPC Interface Controller" },
    { 0x8086, 0x2922, "82801IR/IO/IH (ICH9R/DO/DH) 6 port SATA Controller [AHCI mode]" },
    { 0x8086, 0x29C0, "82G33/G31/P35/P31 Express DRAM Controller" },
    { 0x8086, 0x7000, "82371SB PIIX3 ISA [Natoma/Triton II]" }, { 0x8086, 0x7010, "82371SB PIIX3 IDE [Natoma/Triton II]" },
    { 0x8086, 0x7020, "82371SB PIIX3 USB [Natoma/Triton II]" }, { 0x8086, 0x7113, "82371AB/EB/MB PIIX4 ACPI" },
};

static FILE *ids;
static int numbers, verbose;

static void usage(void)
{
    fprintf(stderr, "usage: lspci [-nv] [-s [BUS:]DEVICE[.FUNCTION]] [-d [VENDOR]:[PRODUCT]]\n");
    exit(1);
}

/* The rest of a line of pci.ids "TABS id  name", if it is about id */
static const char *entry(char *line, int tabs, unsigned id)
{
    char *end;

    for (int i = 0; i < tabs; i++)
        if (*line++ != '\t')
            return NULL;
    if (*line == '\t' || strtoul(line, &end, 16) != id || end != line + 4 || strncmp(end, "  ", 2))
        return NULL;
    end[strcspn(end, "\r\n")] = '\0';

    return end + 2;
}

/* Vendors start a line, their products follow with a tab */
static int lookup(unsigned vendor, int product, char *name, size_t size)
{
    static char line[512];
    const char *s = NULL;
    int inside = 0;

    if (ids == NULL)
        return 0;
    rewind(ids);
    while (s == NULL && fgets(line, sizeof(line), ids)) {
        if (line[0] == '#' || line[0] == '\n')
            continue;
        /* After the vendors come the classes, "C 00" */
        if (line[0] == 'C' && line[1] == ' ')
            break;
        if (line[0] != '\t') {
            if (inside)
                break;
            s = entry(line, 0, vendor);
            inside = s != NULL;
            if (product != ANY)
                s = NULL;
        } else if (inside) {
            s = entry(line, 1, (unsigned) product);
        }
    }
    if (s == NULL)
        return 0;
    snprintf(name, size, "%s", s);

    return 1;
}

static const char *vendor_name(unsigned vendor)
{
    static char name[256];

    if (lookup(vendor, ANY, name, sizeof(name)))
        return name;
    for (size_t i = 0; i < ARR_SIZE(vendors); i++)
        if (vendors[i].id == vendor)
            return vendors[i].name;
    snprintf(name, sizeof(name), "Vendor %04x", vendor);

    return name;
}

static const char *product_name(unsigned vendor, unsigned product)
{
    static char name[256];

    if (lookup(vendor, (int) product, name, sizeof(name)))
        return name;
    for (size_t i = 0; i < ARR_SIZE(products); i++)
        if (products[i].vendor == vendor && products[i].id == product)
            return products[i].name;
    snprintf(name, sizeof(name), "Device %04x", product);

    return name;
}

static const char *class_name(unsigned class)
{
    int major = (int) (class >> 16), minor = (int) (class >> 8 & 0xFF);

    for (size_t i = 0; i < ARR_SIZE(classes); i++)
        if (classes[i].class == major && (classes[i].subclass == minor || classes[i].subclass == ANY))
            return classes[i].name;

    return "Unknown class";
}

/* Vendor and product, as asked with -n */
static void print_ids(unsigned vendor, unsigned product)
{
    if (numbers == 1) {
        printf("%04x:%04x", vendor, product);
        return;
    }
    printf("%s ", vendor_name(vendor));
    printf("%s", product_name(vendor, product));
    if (numbers > 1)
        printf(" [%04x:%04x]", vendor, product);
}

static void print_details(const struct device *d)
{
    if (d->board_vendor != 0 && d->board_vendor != 0xFFFF) {
        printf("\tSubsystem: ");
        print_ids(d->board_vendor, d->board);
        printf("\n");
    }
    if (strcmp(d->irq, "-"))
        printf("\tIRQ %s\n", d->irq);
    for (int i = 0; i < 6; i++) {
        unsigned bar = d->bars[i];

        if (bar == 0)
            continue;
        if (bar & 1) {
            /* Some leave the register there without an address */
            if (bar & ~3u)
                printf("\tI/O ports at %04x\n", bar & ~3u);
            continue;
        }
        if ((bar & 6) == 4 && i < 5) {
            printf("\tMemory at %08llx (64-bit, ", (unsigned long long) d->bars[i + 1] << 32 | (bar & ~0xFu));
            i++;
        } else {
            printf("\tMemory at %08x (32-bit, ", bar & ~0xFu);
        }
        printf("%sprefetchable)\n", bar & 8 ? "" : "non-");
    }
    printf("\n");
}

static void print_device(const struct device *d)
{
    printf("%02x:%02x.%u ", d->bus, d->slot, d->function);
    if (numbers == 1)
        printf("%04x: ", d->class >> 8);
    else if (numbers > 1)
        printf("%s [%04x]: ", class_name(d->class), d->class >> 8);
    else
        printf("%s: ", class_name(d->class));
    print_ids(d->vendor, d->product);
    if (d->revision != 0)
        printf(" (rev %02x)", d->revision);
    printf("\n");
    if (verbose)
        print_details(d);
}

static int parse(char *line, struct device *d)
{
    int used = 0, n;

    memset(d, 0, sizeof(*d));
    if (sscanf(line, "%x:%x.%u %x %x:%x %x %x:%x %7s%n", &d->bus, &d->slot, &d->function, &d->class, &d->vendor,
               &d->product, &d->revision, &d->board_vendor, &d->board, d->irq, &used) != 10)
        return 0;
    for (line += used; sscanf(line, " %d=%n", &n, &used) == 1 && n >= 0 && n < 6; ) {
        line += used;
        d->bars[n] = (unsigned) strtoul(line, &line, 16);
    }

    return 1;
}

/* A hexadecimal number up to max, ANY if there is nothing or "*". Moves *s after it */
static int filter(const char **s, unsigned max)
{
    char *end;
    unsigned long v;

    if (**s == '*') {
        (*s)++;
        return ANY;
    }
    if (**s == '\0' || strchr(":.", **s))
        return ANY;
    v = strtoul(*s, &end, 16);
    if (end == *s || v > max)
        usage();
    *s = end;

    return (int) v;
}

static int matches(int wanted, unsigned value)
{
    return wanted == ANY || (unsigned) wanted == value;
}

int main(int argc, char **argv)
{
    int bus = ANY, slot = ANY, function = ANY, vendor = ANY, product = ANY, opt;
    struct device d;
    char line[256];
    const char *s;
    FILE *f;

    while ((opt = getopt(argc, argv, "d:ns:v")) != -1) {
        switch (opt) {
        case 'd':
            s = optarg;
            vendor = filter(&s, 0xFFFF);
            if (*s++ != ':')
                usage();
            product = filter(&s, 0xFFFF);
            if (*s != '\0')
                usage();
            break;
        case 'n':
            numbers++;
            break;
        case 's':
            s = optarg;
            if (strchr(s, ':')) {
                bus = filter(&s, 0xFF);
                if (*s++ != ':')
                    usage();
            }
            slot = filter(&s, 0x1F);
            if (*s == '.') {
                s++;
                function = filter(&s, 7);
            }
            if (*s != '\0')
                usage();
            break;
        case 'v':
            verbose = 1;
            break;
        default:
            usage();
        }
    }
    if (optind < argc)
        usage();

    f = fopen("/proc/pci", "r");
    if (f == NULL)
        err(1, "/proc/pci");
    if (numbers != 1)
        ids = fopen(PCI_IDS, "r");
    while (fgets(line, sizeof(line), f))
        if (parse(line, &d) && matches(bus, d.bus) && matches(slot, d.slot) && matches(function, d.function) &&
            matches(vendor, d.vendor) && matches(product, d.product))
            print_device(&d);
    fclose(f);
    if (fflush(stdout) || ferror(stdout))
        err(1, "write error");

    return 0;
}
