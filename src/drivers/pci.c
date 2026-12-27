#include <drivers/pci.h>
#include <include/asm.h>
#include <libs/print.h>
#include <mm/kheap.h>

static const
char *PCI_CLASSCODES[] = {
    "Unclassified", "Mass Storage Controller", "Network Controller", "Display Controller",
    "Multimedia Controller", "Memory Controller", "Bridge", "Simple Communication Controller",
    "Base System Peripheral", "Input Device Controller", "Docking Station", "Processor", "Serial Bus Controller",
    "Wireless Controller", "Intelligent Controller", "Satellite Communication Controller", "Encryption Controller",
    "Signal Processing Controller", "Processing Accelerator", "Non-Essential Instrumentation", "Reserved"
};

static const
char *PCI_UNCLASSIFIED[] = {
    "Non-VGA-Compatible Unclassified Device",
    "VGA-Compatible Unclassified Device"
};

static const
char *PCI_MASS_STORAGE[] = {
    "SCSI Bus Controller", "IDE Controller", "Floppy Disk Controller", "IPI Bus Controller",
    "RAID Controller", "ATA Controller", "Serial ATA Controller", "Serial Attached SCSI Controller",
    "Non-Volatile Memory Controller"
};

static const
char *PCI_NETWORK_CONTROLLER[] = {
    "Ethernet Controller", "Token Ring Controller", "FDDI Controller",
    "ATM Controller", "SDN Controller", "WorldFip Controller", "PICMG 2.14 Multi Computing Controller",
    "Infiniband Controller", "Fabric Controller"
};

static const
char *PCI_DISPLAY_CONTROLLER[] = {
    "VGA Compatible Controller",
    "XGA Controller",
    "3D Controller (Not VGA-Compatible)"
};

static const
char *PCI_MULTIMEDIA_CONTROLLER[] = {
    "Multimedia Video Controller",
    "Multimedia Audio Controller",
    "Computer Telephony Device",
    "Audio Device"
};

static const
char *PCI_MEMORY_CONTROLLER[] = {
    "RAM Controller",
    "Flash Controller"
};

static const
char *PCI_BRIDGE[] = {
    "Host Bridge", "ISA Bridge", "EISA Bridge", "MCA Bridge", "PCI-to-PCI Bridge",
    "PCMCIA Bridge", "NuBus Bridge", "CardBus Bridge", "RACEway Bridge", "PCI-to-PCI Bridge",
    "InfiniBand-to-PCI Host Bridge"
};

static const
char *PCI_COMMS_CONTROLLER[] = {
    "Serial Controller", "Parallel Controller", "Multiport Serial Controller",
    "Modem", "IEEE 488.1/2 (GPIB) Controller", "Smart Card Controller"
};

static const
char *PCI_SYSTEM_PERIPHERAL[] = {
    "PIC", "DMA Controller", "Timer", "RTC Controller", "PCI Hot-Plug Controller", "SD Host controller", "IOMMU"
};

static const
char *PCI_INPUT_CONTROLLER[] = {
    "Keyboard Controller", "Digitizer Pen", "Mouse Controller", "Scanner Controller", "Gameport Controller"
};

static const
char *PCI_DOCKING_STATION[] = {"Generic"};

static const
char *PCI_PROCESSOR[] = {"386", "486", "Pentium", "Pentium Pro", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "Alpha",
                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "PowerPC", 0, 0, 0, 0, 0, 0, 0, 0, 0, 
                         0, 0, 0, 0, 0, 0, "MIPS"};

static const
char *PCI_SERIAL_CONTROLLER[] = {
    "FireWire (IEEE 1394) Controller", "ACCESS Bus Controller", "SSA", "USB Controller", "Fibre Channel",
    "SMBus Controller", "InfiniBand Controller", "IPMI Interface", "SERCOS Interface (IEC 61491)",
    "CANbus Controller"
};

static const
char *PCI_WIRELESS_CONTROLLER[] = {
    "iRDA Compatible Controller", "Consumer IR Controller", "RF Controller", "Bluetooth Controller",
    "Broadband Controller", "Ethernet Controller", "Ethernet Controller"
};

static const
char **PCI_SUBCLASSES[] = {
    PCI_UNCLASSIFIED, PCI_MASS_STORAGE, PCI_NETWORK_CONTROLLER, PCI_DISPLAY_CONTROLLER, PCI_MULTIMEDIA_CONTROLLER,
    PCI_MEMORY_CONTROLLER, PCI_BRIDGE, PCI_COMMS_CONTROLLER, PCI_SYSTEM_PERIPHERAL, PCI_INPUT_CONTROLLER, PCI_DOCKING_STATION,
    PCI_PROCESSOR, PCI_SERIAL_CONTROLLER, PCI_WIRELESS_CONTROLLER
};


void pci_config_write_long(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint32_t value)
{
    pci_config_read_long(bus, device, function, offset);

    outl(CONFIG_DATA, value);
    
    return;
}

uint32_t pci_config_read_long(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset)
{
    uint32_t data;
    uint32_t address;
    uint32_t cfunction = (uint32_t) function;
    uint32_t cdevice = (uint32_t) device;
    uint32_t cbus = (uint32_t) bus;

    address = (uint32_t) (offset & 0xFC) | cfunction << 8 | 
               cdevice << 11 | cbus << 16 | ENABLE_BIT;
    
    outl(CONFIG_ADDRESS, address);

    data = inl(CONFIG_DATA);

    return data;
}

void pci_enable(uint8_t bus, uint8_t device, uint32_t bits)
{
    // The status bits in the high half are cleared by writing ones
    pci_config_write_long(bus, device, 0, PCI_COMMAND, (REG1(bus, device) & 0xFFFF) | bits);
}

uint32_t pci_bar_size(uint8_t bus, uint8_t device, uint8_t offset)
{
    uint32_t command = REG1(bus, device) & 0xFFFF;
    uint32_t bar = pci_config_read_long(bus, device, 0, offset), mask;

    // The device must not answer at the address used to probe
    pci_config_write_long(bus, device, 0, PCI_COMMAND, command & ~(uint32_t) (PCI_CMD_IO | PCI_CMD_MEM));
    pci_config_write_long(bus, device, 0, offset, 0xFFFFFFFF);
    mask = pci_config_read_long(bus, device, 0, offset) & ~0xFu;
    pci_config_write_long(bus, device, 0, offset, bar);
    pci_config_write_long(bus, device, 0, PCI_COMMAND, command);

    return ~mask + 1;
}

const char *pci_get_class(uint8_t classcode)
{
    if (classcode == 0xFF)
        return "Unassigned Class (Vendor specific)";
    else if(classcode == 0x40)
        return "Co-Processor";
    else if(classcode >= ARR_SIZE(PCI_CLASSCODES))
        return "Reserved";

    return PCI_CLASSCODES[classcode];
}

const char *pci_get_subclass(uint8_t classcode, uint8_t subclasscode)
{
    if(classcode >= 0x13)
        return NULL;
    if(subclasscode == 0x80) // Generic device
        return pci_get_class(classcode);
    
    return PCI_SUBCLASSES[classcode][subclasscode];
}

struct pci_device_info *pci_read_device_info(uint8_t bus, uint8_t device, struct pci_device_info *pci_dev)
{
    uint32_t reg_zero = REG0(bus, device);
    uint32_t reg_two = REG2(bus, device);
    uint32_t reg_three = REG3(bus, device);

    pci_dev->bus = bus;
    pci_dev->device_number = device;
    pci_dev->vendor_id = REG_WORD(reg_zero, VENDOR_OFFSET);
    pci_dev->device_id = REG_WORD(reg_zero, DEVICEID_OFFSET);
    pci_dev->revision_id = REG_BYTE(reg_two, REVISIONID_OFFSET);
    pci_dev->prog_if = REG_BYTE(reg_two, PROGIF_OFFSET);
    pci_dev->subclass = REG_BYTE(reg_two, SUBCLASS_OFFSET);
    pci_dev->class_code = REG_BYTE(reg_two, CLASSCODE_OFFSET);
    pci_dev->header_type = REG_BYTE(reg_three, HEADERTYPE_OFFSET);

    return pci_dev;
}

uint8_t pci_read_device_status(uint8_t bus, uint8_t device)
{
    uint32_t reg_one = REG1(bus, device);
    uint8_t status;

    status = REG_BYTE(reg_one, STATUS_OFFSET);

    return status;
}

uint32_t pci_get_device_num()
{
    struct pci_device_info dev_info;
    struct pci_device_info *dev_info_ptr = &dev_info;
    uint32_t num = 0;

    for (uint16_t bus = 0; bus < 256; bus++)
        for (uint8_t dev = 0; dev < 32; dev++) {
            pci_read_device_info(bus, dev, dev_info_ptr);
            if (dev_info_ptr->device_id != 0xFFFF) {
                num++;
            }
        }

    return num;
}

void devs_list_destroy(struct devs_list *devs)
{
    for (size_t i=0; i < devs->len; i++) {
        kfree(devs->buffer[i]);
    }
    kfree(devs->buffer);
    kfree(devs);
}

struct devs_list *devs_list_init(size_t len)
{
    struct devs_list *ret;

    ret = kalloc(sizeof(*ret));
    if (ret == NULL)
        return NULL;
    ret->len = len;
    ret->buffer = kcalloc(ret->len, sizeof(struct pci_device_info *));
    if (ret->buffer == NULL)
        return NULL;
    
    for (size_t i=0; i < ret->len; i++) {
        ret->buffer[i] = kalloc(sizeof(struct pci_device_info));
        if (ret->buffer[i] == NULL) {
            ret->len = i;
            devs_list_destroy(ret);
            return NULL;
        }
    }

    return ret;
}

void pci_scan_devices(struct devs_list *devs, size_t devs_n)
{
    size_t i = 0;

    for (uint8_t dev = 0; dev < devs_n; dev++) {
        pci_read_device_info(0, (uint8_t) dev, devs->buffer[i]);
        if (devs->buffer[i]->device_id != 0xFFFF)
            i++;
    }

    return;
}

uint32_t pci_func_read(const struct pci_func *f, uint8_t offset)
{
    return pci_config_read_long(f->bus, f->device, f->function, offset);
}

void pci_func_write(const struct pci_func *f, uint8_t offset, uint32_t value)
{
    pci_config_write_long(f->bus, f->device, f->function, offset, value);
}

void pci_func_write_word(const struct pci_func *f, uint8_t offset, uint16_t value)
{
    pci_func_read(f, offset);
    outw(CONFIG_DATA + (offset & 2), value);
}

#define CLASS_BRIDGE        0x06
#define SUBCLASS_PCI        0x04
#define BUS_NUMBERS         0x18    // of a bridge: primary, secondary

static void find_on_bus(uint8_t bus, uint8_t classcode, uint8_t subclass, void (*fn)(const struct pci_func *, void *),
                        void *arg)
{
    for (uint8_t dev = 0; dev < 32; dev++) {
        int functions = 1;

        for (uint8_t i = 0; i < functions; i++) {
            struct pci_func f = { .bus = bus, .device = dev, .function = i };
            uint32_t id = pci_func_read(&f, REG0_OFFSET), class;

            if ((id & 0xFFFF) == 0xFFFF)
                continue;
            if (i == 0 && (REG3(bus, dev) & (0x80u << 16)))
                functions = 8;
            class = pci_func_read(&f, REG2_OFFSET);
            f.vendor_id = (uint16_t) id;
            f.device_id = (uint16_t) (id >> 16);
            f.prog_if = (uint8_t) (class >> 8);
            if ((class >> 24) == classcode && ((class >> 16) & 0xFF) == subclass)
                fn(&f, arg);
            if ((class >> 16) == ((CLASS_BRIDGE << 8) | SUBCLASS_PCI)) {
                uint8_t behind = (uint8_t) (pci_func_read(&f, BUS_NUMBERS) >> 8);

                if (behind > bus)
                    find_on_bus(behind, classcode, subclass, fn, arg);
            }
        }
    }
}

void pci_find_class(uint8_t classcode, uint8_t subclass, void (*fn)(const struct pci_func *, void *), void *arg)
{
    find_on_bus(0, classcode, subclass, fn, arg);
}
