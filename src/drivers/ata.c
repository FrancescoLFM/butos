#include <drivers/ata.h>
#include <include/asm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <mm/kheap.h>
#include <drivers/pci.h>
#include <arch/idt.h>
#include <mm/vmm.h>

/* Bus master registers of a channel (BAR 4 of the IDE controller) */
#define BM_COMMAND      0
#define BM_STATUS       2
#define BM_TABLE        4
#define BM_CMD_START    0x01
#define BM_CMD_TO_RAM   0x08
#define BM_ST_ACTIVE    0x01
#define BM_ST_ERROR     0x02
#define BM_ST_IRQ       0x04

/* A piece of the buffer of a DMA transfer: it can't cross 64 KiB */
struct prd {
    uint32_t addr;
    uint16_t len;               /* 0: 64 KiB */
    uint16_t flags;
} __packed;

#define PRD_LAST        0x8000
#define PRD_MAX         4

/*
 * Reads of the status before giving up on a DMA transfer. Each takes about a microsecond, less in
 * an emulator. The first is for drives that already answered, the second to see if DMA works.
 */
#define DMA_POLLS       20000000
#define DMA_POLLS_PROBE 3000000
/* The same for everything else: a disk that was asleep takes seconds */
#define PIO_POLLS       20000000

static ata_status ata_drive_access_dma(struct ata_drive *drive_ptr, uint8_t direction, uint8_t sector_n, uint32_t lba, uint8_t *buff,
                                       uint32_t polls);

static void ata_channel_init(struct ata_channel *channel_ptr, uint8_t channel_n, const struct pci_func *ide)
{
    uint8_t native = (uint8_t) (IDE_CHANN1_NATIVE << (2 * channel_n)), can_switch = (uint8_t) (IDE_COMPATIBLE1 << (2 * channel_n));
    uint8_t prog_if = (uint8_t) (pci_func_read(ide, REG2_OFFSET) >> 8);
    uint32_t bar4 = pci_func_read(ide, BAR4_OFFSET);

    /* The ports of the first PCs, not those of the BARs */
    if ((prog_if & native) && (prog_if & can_switch))
        pci_func_write(ide, REG2_OFFSET, (pci_func_read(ide, REG2_OFFSET) & 0xFFFF00FF) | ((uint32_t) (prog_if & ~native) << 8));
    channel_ptr->base = channel_n == ATA_PRIMARY ? ATA_PRIMARY_BASE : ATA_SECONDARY_BASE;
    channel_ptr->ctrl = channel_n == ATA_PRIMARY ? ATA_PRIMARY_CTRL : ATA_SECONDARY_CTRL;
    channel_ptr->bus_master = 0;
    if ((bar4 & 1) && (bar4 & 0xFFF0)) {
        channel_ptr->bus_master = (uint16_t) ((bar4 & 0xFFF0) + channel_n * 8);
        pci_func_write_word(ide, PCI_COMMAND, (uint16_t) (pci_func_read(ide, PCI_COMMAND) | PCI_CMD_IO | PCI_CMD_MASTER));
    }
}

/* Takes the drives of the channel out of whatever they were doing */
static void ata_reset(struct ata_drive *drive_ptr)
{
    ata_write_ctrl(drive_ptr, ATA_REG_CONTROL, ATA_CTRL_RESET | drive_ptr->nIEN);
    ata_drive_delay(drive_ptr);
    ata_write_ctrl(drive_ptr, ATA_REG_CONTROL, drive_ptr->nIEN);
    for (uint32_t i = 0; i < DMA_POLLS && (ata_read_ctrl(drive_ptr, ATA_REG_ALTSTATUS) & ATA_SR_BSY); i++);
    ata_select_drive(drive_ptr);
}

/*
 * Two controllers may be set to the same ports: the drive answers to both, but only one of them
 * can move its data. DMA is used if it reads the same as PIO.
 */
static void ata_probe_dma(struct ata_drive *drive_ptr)
{
    uint8_t *pio, *dma;

    if (drive_ptr->channel->bus_master == 0)
        return;
    pio = kalloc(2 * ATA_SECTOR_SIZE);
    if (pio == NULL) {
        drive_ptr->channel->bus_master = 0;
        return;
    }
    dma = pio + ATA_SECTOR_SIZE;
    if (ata_drive_access_pio(drive_ptr, ATA_READ, 1, 0, pio) == ATA_SUCCESS) {
        /* Different in every byte, so that it can't be right by chance */
        for (int i = 0; i < ATA_SECTOR_SIZE; i++)
            dma[i] = (uint8_t) ~pio[i];
        if (ata_drive_access_dma(drive_ptr, ATA_READ, 1, 0, dma, DMA_POLLS_PROBE) != ATA_SUCCESS ||
            memcmp(pio, dma, ATA_SECTOR_SIZE) != 0)
            drive_ptr->channel->bus_master = 0;
    }
    kfree(pio);
}

struct ata_drive *ata_drive_init(uint8_t channel_n, uint8_t drive_n, const struct pci_func *ide)
{
    struct {
        struct ata_drive drive;     /* first: ata_drive_fini frees everything through it */
        struct ata_channel channel;
        struct ata_drive_info ident;
    } *all = kcalloc(1, sizeof(*all));
    struct ata_drive *drive_ptr;

    if (all == NULL)
        return NULL;
    drive_ptr = &all->drive;
    drive_ptr->channel = &all->channel;
    drive_ptr->ident = &all->ident;
    drive_ptr->drive_n = drive_n & 1;

    ata_channel_init(drive_ptr->channel, channel_n, ide);
    ata_disable_int(drive_ptr);
    ata_select_drive(drive_ptr);
    if (ata_drive_identify(drive_ptr) == ATA_NOT_FOUND) {
        ata_drive_fini(drive_ptr);
        return NULL;
    }
    ata_probe_dma(drive_ptr);

    return drive_ptr;
}

uint8_t ata_read(struct ata_drive *drive_ptr, uint8_t reg)
{
    return inb(drive_ptr->channel->base + reg);
}

uint16_t ata_read_word(struct ata_drive *drive_ptr, uint8_t reg)
{
    return inw(drive_ptr->channel->base + reg);
}

uint8_t ata_read_ctrl(struct ata_drive *drive_ptr, uint8_t reg)
{
    return inb(drive_ptr->channel->ctrl + reg);
}

void ata_write(struct ata_drive *drive_ptr, uint8_t reg, uint8_t data)
{
    outb(drive_ptr->channel->base + reg, data);
}

void ata_write_word(struct ata_drive *drive_ptr, uint8_t reg, uint16_t data)
{
    outw(drive_ptr->channel->base + reg, data);
}

void ata_write_ctrl(struct ata_drive *drive_ptr, uint8_t reg, uint8_t data)
{
    outb(drive_ptr->channel->ctrl + reg, data);
}

void ata_select_drive(struct ata_drive *drive_ptr)
{
    ata_write(drive_ptr, ATA_REG_HDDEVSEL, drive_ptr->drive_n << 4);
    ata_drive_delay(drive_ptr);
}

void ata_disable_int(struct ata_drive *drive_ptr)
{
    ata_write_ctrl(drive_ptr, ATA_REG_CONTROL, drive_ptr->nIEN = 2);
}

ata_status ata_drive_read_buffer(struct ata_drive *drive_ptr, uint8_t *buffer, uint32_t buff_len)
{
    for (uint32_t i = 0; i < buff_len; i += ATA_SECTOR_SIZE) {
        ata_drive_delay(drive_ptr);
        if (ata_drive_wait(drive_ptr))
            return ATA_SR_ERR;
        insw((uint16_t) (drive_ptr->channel->base + ATA_REG_DATA), buffer + i, ATA_SECTOR_SIZE / 2);
    }

    return ATA_SUCCESS;
}

ata_status ata_drive_read_buffer_reverse(struct ata_drive *drive_ptr, uint8_t *buffer, uint32_t buff_len)
{
    uint32_t i = 0;
    uint16_t data;

    do {
        if(ata_drive_wait(drive_ptr)) {
            return ATA_SR_ERR;
        }
            
        data = ata_read_word(drive_ptr, ATA_REG_DATA);
        
        buffer[i++] = (uint8_t) (data >> 8);
        buffer[i++] = (uint8_t) (data & 0xFF);
    } while (i < buff_len);

    return ATA_SUCCESS;
}

ata_status ata_drive_identify(struct ata_drive *drive_ptr)
{
    uint8_t buffer[ATA_IDENT_BYTES];

    /* Nobody drives the bus: there is no channel at these ports */
    if (ata_read(drive_ptr, ATA_REG_STATUS) == 0xFF)
        return ATA_NOT_FOUND;
    /* Registers that don't keep what is written: nor is there a drive */
    ata_write(drive_ptr, ATA_REG_LBA0, 0x55);
    ata_write(drive_ptr, ATA_REG_LBA1, 0xAA);
    if (ata_read(drive_ptr, ATA_REG_LBA0) != 0x55 || ata_read(drive_ptr, ATA_REG_LBA1) != 0xAA)
        return ATA_NOT_FOUND;
    ata_write(drive_ptr, ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_drive_delay(drive_ptr);
    if (ata_read(drive_ptr, ATA_REG_STATUS) == LOW) {
        #ifdef DEBUG

        puts("NO ATA DRIVE FOUND\n");
        
        #endif
        return ATA_NOT_FOUND;
    }

    if(ata_drive_read_buffer_reverse(drive_ptr, buffer, ATA_IDENT_BYTES))
        return ATA_NOT_FOUND;

    drive_ptr->ident->type = (buffer[ATA_IDENT_CONF] >> ATA_IDENT_TYPE_BIT);
    drive_ptr->ident->max_lba = ATA_IDENT_MAX_LBA(buffer);
    
    memcpy(drive_ptr->ident->serial, &(buffer[ATA_IDENT_SERIAL]), ATA_IDENT_SERIAL_LEN);
    drive_ptr->ident->serial[ATA_IDENT_SERIAL_LEN-1] = '\0';

    memcpy(drive_ptr->ident->model, &(buffer[ATA_IDENT_MODEL]), ATA_IDENT_MODEL_LEN);
    drive_ptr->ident->model[ATA_IDENT_MODEL_LEN-1] = '\0';

    #ifdef DEBUG

    puts("ATA drive identified!\n");
    printk("TYPE: %d\n", drive_ptr->ident->type);
    printk("MAX LBA: %d\n", drive_ptr->ident->max_lba);
    printk("SERIAL: %s\n", drive_ptr->ident->serial);
    printk("MODEL: %s\n", drive_ptr->ident->model);

    #endif

    return ATA_FOUND;
}

/* The address of a transfer goes in the registers of the drive */
static void ata_setup(struct ata_drive *drive_ptr, uint8_t sector_n, uint32_t lba)
{
    if (drive_ptr->ident->max_lba >= HIGH)
        ata_write(drive_ptr, ATA_REG_HDDEVSEL, SETUP_HDDSEL_PIO(HIGH, lba, drive_ptr->drive_n));
    else
        ata_write(drive_ptr, ATA_REG_HDDEVSEL, SETUP_HDDSEL_PIO(LOW, lba, drive_ptr->drive_n));

    /* The other drive of the channel may have been the current one */
    ata_drive_delay(drive_ptr);
    ata_write(drive_ptr, ATA_REG_LBA0, LBA_LOW(lba));
    ata_write(drive_ptr, ATA_REG_LBA1, LBA_MID(lba));
    ata_write(drive_ptr, ATA_REG_LBA2, LBA_HIGH(lba));
    ata_write(drive_ptr, ATA_REG_SECCOUNT0, sector_n);
}

static void ata_flush(struct ata_drive *drive_ptr)
{
    ata_write(drive_ptr, ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    for (uint32_t i = 0; i < PIO_POLLS && (ata_read(drive_ptr, ATA_REG_STATUS) & ATA_SR_BSY); i++);
}

/*
 * The controller moves the data by itself, buff is contiguous in physical memory as
 * everything the kernel allocates. Polled, like PIO: the filesystems don't expect to sleep.
 */
static ata_status ata_drive_access_dma(struct ata_drive *drive_ptr, uint8_t direction, uint8_t sector_n, uint32_t lba, uint8_t *buff,
                                       uint32_t polls)
{
    static struct prd table[PRD_MAX] __attribute__((aligned(64)));
    uint16_t bm = drive_ptr->channel->bus_master;
    uint8_t dir = direction == ATA_READ ? BM_CMD_TO_RAM : 0, status;
    uint32_t left = sector_n * ATA_SECTOR_SIZE, addr = virt_to_phys(buff);
    int n = 0;

    while (left > 0) {
        uint32_t len = MIN(left, 0x10000 - (addr & 0xFFFF));

        table[n].addr = addr;
        table[n].len = (uint16_t) len;
        table[n].flags = 0;
        addr += len;
        left -= len;
        n++;
    }
    table[n - 1].flags = PRD_LAST;

    outb(bm + BM_COMMAND, 0);
    outl(bm + BM_TABLE, virt_to_phys(table));
    outb(bm + BM_STATUS, inb(bm + BM_STATUS) | BM_ST_ERROR | BM_ST_IRQ);    /* cleared by writing ones */
    outb(bm + BM_COMMAND, dir);
    ata_setup(drive_ptr, sector_n, lba);
    ata_write(drive_ptr, ATA_REG_COMMAND, direction == ATA_READ ? ATA_CMD_READ_DMA : ATA_CMD_WRITE_DMA);
    outb(bm + BM_COMMAND, dir | BM_CMD_START);
    do
        status = inb(bm + BM_STATUS);
    while ((status & (BM_ST_ACTIVE | BM_ST_ERROR)) == BM_ST_ACTIVE && --polls > 0);
    outb(bm + BM_COMMAND, dir);
    if (polls == 0) {
        ata_reset(drive_ptr);
        return ATA_SR_ERR;
    }
    for (polls = PIO_POLLS; polls > 0 && (ata_read_ctrl(drive_ptr, ATA_REG_ALTSTATUS) & ATA_SR_BSY); polls--);
    if ((status & BM_ST_ERROR) || (ata_read(drive_ptr, ATA_REG_STATUS) & (ATA_SR_ERR | ATA_SR_DF | ATA_SR_DRQ)))
        return ATA_SR_ERR;
    if (direction == ATA_WRITE)
        ata_flush(drive_ptr);

    return ATA_SUCCESS;
}

ata_status ata_drive_access_pio(struct ata_drive *drive_ptr, uint8_t direction, uint8_t sector_n, uint32_t lba, uint8_t *buff)
{
    uint32_t i = 0;
    uint16_t rw_val;
    uint32_t buff_len = sector_n * ATA_SECTOR_SIZE;

    ata_setup(drive_ptr, sector_n, lba);

    if (direction == ATA_READ) {
        #ifdef DEBUG
        printk("Reading %d sectors at 0x%x\n", sector_n, lba);
        #endif
        ata_write(drive_ptr, ATA_REG_COMMAND, ATA_CMD_READ_PIO);

        return ata_drive_read_buffer(drive_ptr, buff, buff_len);
    }
    else if (direction == ATA_WRITE) {
        #ifdef DEBUG
        printk("Writing %d sectors at 0x%x\n", sector_n, lba);
        #endif
        ata_write(drive_ptr, ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

        do {
            if (ata_drive_wait(drive_ptr)) {
                return ATA_SR_ERR;
            }
            
            rw_val = buff[i++];
            rw_val |= (uint16_t) (buff[i++]) << 8;
            ata_write_word(drive_ptr, ATA_REG_DATA, rw_val);
        } while (i < buff_len);

        ata_flush(drive_ptr);
    }

    return ATA_SUCCESS;
}

static ata_status ata_drive_access(struct ata_drive *drive_ptr, uint8_t direction, uint8_t sector_n, uint32_t lba, uint8_t *buff)
{
    //! Not implemented
    if (drive_ptr->ident->type == ATAPI)
        return ATA_NOT_FOUND;
    if (lba >= drive_ptr->ident->max_lba)
        return ATA_SR_ERR;
    if (drive_ptr->channel->bus_master != 0 && !((uintptr_t) buff & 1)) {
        if (ata_drive_access_dma(drive_ptr, direction, sector_n, lba, buff, DMA_POLLS) == ATA_SUCCESS)
            return ATA_SUCCESS;
        printk("ata: DMA error at sector %u, trying without\n", lba);
    }

    return ata_drive_access_pio(drive_ptr, direction, sector_n, lba, buff);
}

ata_status ata_drive_read(struct ata_drive *drive_ptr, uint8_t sector_n, uint32_t lba, uint8_t *buff)
{
    return ata_drive_access(drive_ptr, ATA_READ, sector_n, lba, buff);
}

ata_status ata_drive_write(struct ata_drive *drive_ptr, uint8_t sector_n, uint32_t lba, uint8_t *buff)
{
    return ata_drive_access(drive_ptr, ATA_WRITE, sector_n, lba, buff);
}


ata_status ata_drive_get_status(struct ata_drive *drive_ptr)
{
   return ata_read(drive_ptr, ATA_REG_ALTSTATUS);
}

void ata_drive_print_status(struct ata_drive *drive_ptr)
{
    uint8_t status = ata_read(drive_ptr, ATA_REG_STATUS);

    printk_c(GREEN, "DRIVE %d STATUS:\n", drive_ptr->drive_n);

    if (status & ATA_SR_ERR) {
        printk_c(GREEN, "ERROR\n");
        ata_drive_print_error(drive_ptr);
    }

    if (status & ATA_SR_IDX)
        printk_c(GREEN, "INDEX\n");

    if (status & ATA_SR_CORR)
        printk_c(GREEN, "CORRECTED DATA\n");

    if (status & ATA_SR_DRQ)
        printk_c(GREEN, "DATA REQUEST READY\n");

    if (status & ATA_SR_DSC)
        printk_c(GREEN, "DRIVE SEEK COMPLETE\n");

    if (status & ATA_SR_DF)
        printk_c(GREEN, "DRIVE WRITE FAULT\n");

    if (status & ATA_SR_DRDY)
        printk_c(GREEN, "DRIVE READY\n");

    if (status & ATA_SR_BSY)
        printk_c(GREEN, "DRIVE BUSY\n");
}

void ata_drive_print_error(struct ata_drive *drive_ptr)
{
    uint8_t error = ata_read(drive_ptr, ATA_REG_ERROR);

    printk_c(RED, "DRIVE %d ERRORS: (0x%x)\n", drive_ptr->drive_n, error);

    if (error & ATA_ER_AMNF)
        printk_c(RED, "No address mark\n");

    if (error & ATA_ER_TK0NF)
        printk_c(RED, "Track 0 not found\n");

    if (error & ATA_ER_ABRT)
        printk_c(RED, "Command aborted\n");

    if (error & ATA_ER_MCR)
        printk_c(RED, "Media change request\n");

    if (error & ATA_ER_IDNF)
        printk_c(RED, "ID mark not found\n");

    if (error & ATA_ER_MC)
        printk_c(RED, "Media changed\n");

    if (error & ATA_ER_UNC)
        printk_c(RED, "Uncorrectable data\n");

    if (error & ATA_ER_BBK)
        printk_c(RED, "Bad block\n");
}

void ata_drive_delay(struct ata_drive *drive_ptr)
{
    for(uint32_t i = 0; i < 4; i++) {
        ata_read_ctrl(drive_ptr, ATA_REG_ALTSTATUS);
    }
}

ata_status ata_drive_wait(struct ata_drive *drive_ptr)
{
    for (uint32_t i = 0; i < PIO_POLLS; i++) {
        uint8_t status = ata_read(drive_ptr, ATA_REG_STATUS);

        if (!(status & ATA_SR_BSY) && (status & (ATA_SR_DRQ | ATA_SR_ERR | ATA_SR_DF)))
            return status & (ATA_SR_ERR | ATA_SR_DF) ? ATA_SR_ERR : ATA_SUCCESS;
    }

    return ATA_SR_ERR;
}

void ata_drive_fini(struct ata_drive *drive_ptr)
{
    kfree(drive_ptr);
}
