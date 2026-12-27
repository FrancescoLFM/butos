#ifndef PCI_H
#define PCI_H

#include <include/def.h>

#define CONFIG_ADDRESS          0xCF8
#define CONFIG_DATA             0xCFC
#define ENABLE_BIT              1 << 31

#define VENDOR_OFFSET           0x0
#define DEVICEID_OFFSET         0x2
#define REVISIONID_OFFSET       0x0
#define PROGIF_OFFSET           0x1
#define SUBCLASS_OFFSET         0x2
#define CLASSCODE_OFFSET        0x3
#define HEADERTYPE_OFFSET       0x2
#define COMMAND_OFFSET          0x0
#define STATUS_OFFSET           0x2
#define INTLINE_OFFSET          0x0
#define INTPIN_OFFSET           0x1

/* Command register, the low half of REG1 */
#define PCI_COMMAND             0x04
#define PCI_CMD_IO              0x0001
#define PCI_CMD_MEM             0x0002
#define PCI_CMD_MASTER          0x0004

#define REG0_OFFSET             0x0
#define REG1_OFFSET             0x4
#define REG2_OFFSET             0x8
#define REG3_OFFSET             0xC

#define REG0(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, REG0_OFFSET))
#define REG1(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, REG1_OFFSET))
#define REG2(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, REG2_OFFSET))
#define REG3(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, REG3_OFFSET))

#define BAR0_OFFSET             0x10
#define BAR1_OFFSET             0x14
#define BAR2_OFFSET             0x18
#define BAR3_OFFSET             0x1C
#define BAR4_OFFSET             0x20

#define BAR0(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, BAR0_OFFSET))
#define BAR1(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, BAR1_OFFSET))
#define BAR2(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, BAR2_OFFSET))
#define BAR3(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, BAR3_OFFSET))
#define BAR4(BUS, DEVICE)       (pci_config_read_long(BUS, DEVICE, 0, BAR4_OFFSET))

#define REG15_OFFSET            0x3C
#define REG15(BUS, DEVICE)      (pci_config_read_long(BUS, DEVICE, 0, REG15_OFFSET))

#define REG_WORD(REG, OFFSET)   ((uint16_t)((REG >> (OFFSET * 8)) & 0xFFFF))
#define REG_BYTE(REG, OFFSET)   ((uint8_t) ((REG >> (OFFSET * 8)) & 0xFF))

#define INT_LINE_OFFSET         0x3C

#define INT_LINE_R(DEV)         (REG_BYTE(pci_config_read_long(DEV.bus, DEV.device_number, 0, INT_LINE_OFFSET), 0))
#define INT_LINE_W(DEV, IRQ)    (pci_config_write_long(DEV.bus, DEV.device_number, 0, INT_LINE_OFFSET, IRQ))

#define IDE_CLASSCODE           0x1
#define IDE_CHANN1_NATIVE       0b00000001
#define IDE_COMPATIBLE1         0b00000010
#define IDE_CHANN2_NATIVE       0b00000100
#define IDE_COMPATIBLE2         0b00000010

struct pci_device_info
{
    uint8_t bus;
    uint8_t device_number;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
    uint8_t revision_id;
    uint8_t header_type;
    uint8_t int_PIN;
    uint8_t int_line;
};


struct devs_list
{
    size_t len;
    struct pci_device_info **buffer;
};

// See https://wiki.osdev.org/PCI for more details

/* A function of a device, on any bus. (The rest of this file only knows function 0) */
struct pci_func
{
    uint8_t bus, device, function;
    uint8_t prog_if;
    uint16_t vendor_id, device_id;
};

/* Calls fn for every function of that class and subclass, bridges crossed */
void pci_find_class(uint8_t classcode, uint8_t subclass, void (*fn)(const struct pci_func *, void *), void *arg);
uint32_t pci_func_read(const struct pci_func *f, uint8_t offset);
void pci_func_write(const struct pci_func *f, uint8_t offset, uint32_t value);
/* 16 bits, for registers whose neighbours must not be written */
void pci_func_write_word(const struct pci_func *f, uint8_t offset, uint16_t value);

void pci_config_write_long(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset, uint32_t value);
uint8_t pci_read_device_status(uint8_t bus, uint8_t device);
uint32_t pci_config_read_long(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset);
// Sets bits (PCI_CMD_*) of the command register
void pci_enable(uint8_t bus, uint8_t device, uint32_t bits);
// Bytes decoded by a memory BAR (BARn_OFFSET), 0 if it doesn't exist
uint32_t pci_bar_size(uint8_t bus, uint8_t device, uint8_t offset);
const char *pci_get_class(uint8_t classcode);
// Returns class if subclass is generic
const char *pci_get_subclass(uint8_t classcode, uint8_t subclasscode);
struct pci_device_info *pci_read_device_info(uint8_t bus, uint8_t device, struct pci_device_info *pci_dev);
uint32_t pci_get_device_num();
void devs_list_destroy(struct devs_list *devs);
struct devs_list *devs_list_init(size_t len);
void pci_scan_devices(struct devs_list *devs, size_t devs_n);

#endif