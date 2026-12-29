/*
 * 2D engine of NVIDIA cards from G84 to GT21x (GeForce 8 to 300, Quadro FX 880M...), except
 * those without memory of their own: fills and copies rectangles of the screen. The modes are
 * still those of the BIOS (vbe.c).
 *
 * There is no manual: registers and structures are those of the Linux driver nouveau (MIT
 * license), mostly as it was in Linux 3.2 and 5.10, whose names are used here.
 *
 * The way to the engine is long. A program writes commands ("methods") in memory and tells
 * PFIFO, which reads them and passes them to the graphics engine, PGRAPH. Both belong to a
 * channel: a block of the memory of the card with a page directory, a hash table with the
 * objects that the commands name, the state of PFIFO and that of PGRAPH (nv50_ctx.c). Here
 * there is a single channel, all of it in one MiB of video memory, which is reached through
 * a window among the registers. It raises no interrupts: requests wait until the card is done,
 * but for uploads.
 *
 * Uploads are copies from the shadow, a copy of the screen in ordinary memory (fb.h), which
 * the card reads by itself. It is the only memory of the computer in its page tables, read-only
 * unless that doesn't work. Nobody waits for them: if the shadow changes meanwhile, whoever changed it asks for
 * another upload.
 */

#include <drivers/video/fb.h>
#include <drivers/video/nv50_ctx.h>
#include <drivers/pci.h>
#include <arch/cpu.h>
#include <include/asm.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define VENDOR_NVIDIA       0x10DE
#define PCI_CLASS_DISPLAY   0x03
#define MMIO_SIZE           0x1000000u

#define PMC_BOOT_0          0x000000
#define PMC_INTR_EN         0x000140
#define PMC_ENABLE          0x000200
#define PMC_PFIFO           0x00000100
#define PMC_PGRAPH          0x00201000
#define PBUS_WINDOW         0x001700    /* what is at PRAMIN, in units of 64 KiB */
#define PBUS_BAR_CHANNEL    0x001704    /* page tables of the apertures, set by the BIOS */
#define PBUS_BAR1           0x001708
#define PBUS_BAR3           0x00170C
#define PUNITS              0x001540
#define PFIFO_INTR          0x002100
#define PFIFO_CACHES        0x002500
#define PFIFO_CHANNEL(n)    (0x002600 + (n) * 4)
#define PFIFO_PUSH          0x003200
#define PFIFO_PULL          0x003250
#define PFIFO_LIST_COUNT    0x0032EC
#define PFIFO_LIST_ADDRESS  0x0032F4
#define BAR_FLUSH           0x070000
#define PFB_VRAM_SIZE       0x10020C
#define PFB_VRAM_KIND       0x100714
#define PFB_TLB_FLUSH       0x100C80
#define PFB_SCRATCH         0x100C08    /* page of ordinary memory that M2MF may read, in units of 256 bytes */
#define PFB_TRAP_INDEX      0x100C90
#define PFB_TRAP_DATA       0x100C94
#define PGRAPH_INTR         0x400100
#define PGRAPH_TRAP         0x400108
#define PGRAPH_DATA_ERROR   0x400110
#define PGRAPH_CTX_STATUS   0x400300
#define PGRAPH_CTX_INDEX    0x400324
#define PGRAPH_CTX_UPLOAD   0x400328
#define PGRAPH_CTX_CURRENT  0x40032C
#define PGRAPH_FIFO         0x400500
#define PGRAPH_STATUS       0x400700
#define PGRAPH_TRAP_ADDRESS 0x400704
#define PGRAPH_TRAP_VALUE   0x400708
#define PGRAPH_M2MF_TRAP    0x406800
/* Of each of the two outputs of the screen (heads), what is in use now: y in the high half */
#define HEAD(n, reg)        (0x610000 + (n) * 0x540 + (reg) + 4)
#define HEAD_CLOCK          0xAD0       /* kHz */
#define HEAD_BLANK_END      0xAE8
#define HEAD_BLANK_START    0xAF0
#define HEAD_TOTAL          0xAF8
#define PRAMIN              0x700000
#define USER(n)             (0xC00000 + (n) * 0x2000)
#define USER_IB_GET         0x88
#define USER_IB_PUT         0x8C

/* Illegal method or class, wrong value, trap */
#define PGRAPH_INTR_ERRORS  0x00300070

#define ENGINE_PGRAPH       0           /* for PFB_TLB_FLUSH */
#define ENGINE_PFIFO        5

/* The MiB of video memory in use. The first 64 KiB are the channel, where structures refer to
   each other by offset; it starts with fixed places */
#define AREA_SIZE           0x100000u
#define CH_ID               0x00000
#define CH_RAMFC            0x00004
#define CH_PGRAPH           0x00020
#define CH_PAGE_DIR         0x00200     /* 2048 entries of 512 MiB */
#define CH_HASH             0x06000     /* objects by name */
#define CH_DMA_ALL          0x0E000
#define CH_DMA_PUSH         0x0E020
#define CH_2D               0x0E040
#define CH_M2MF             0x0E050
#define CH_DMA_NOTIFY       0x0E060
#define AREA_RAMFC          0x10000
#define AREA_CACHE          0x11000
#define AREA_LIST           0x12000
#define AREA_FENCE          0x13000
#define AREA_NOTIFY         0x13100     /* 32 bytes */
#define AREA_IB             0x14000
#define AREA_PUSH           0x18000
#define AREA_PAGE_TABLE     0x20000     /* 8192 pages of 64 KiB */
#define AREA_RAM_TABLE      0x30000     /* 8192 pages of 4 KiB */
#define AREA_CONTEXT        0x40000
#define AREA_TEST           0xC0000

#define CHANNEL             1           /* 0 and 127 can't be used */
#define HASH_BITS           12
#define IB_ORDER            6
#define IB_ENTRIES          (1u << IB_ORDER)
#define PUSH_WORDS          128         /* for each of them */

/* Addresses in the channel: here are the 512 MiB of video memory with the screen */
#define VM_VRAM             0x20000000u
#define VM_SIZE             0x20000000u
/* And here the memory of the computer that it can read: a page for the self test, the shadow */
#define VM_RAM              0x40000000u
#define VM_RAM_SIZE         0x02000000u
#define VM_SHADOW           (VM_RAM + 0x10000)

/* Uploads that may wait for the card. A few: what is on the screen must not get old */
#define MAX_PENDING         8
#define UPLOAD_RECTS        8           /* in each */

/* Any number will do */
#define NAME_DMA_ALL        0xBEEF0201u
#define NAME_DMA_NOTIFY     0xBEEF0301u
#define NAME_2D             0x0000502Du
#define NAME_M2MF           0x00005039u

#define CLASS_2D            0x502D
#define CLASS_M2MF          0x5039      /* memory to memory */
#define SUBCHANNEL_M2MF     2
#define SUBCHANNEL_2D       3

/* Methods of every channel, then of the 2D class */
#define M_OBJECT            0x0000
#define M_SEMAPHORE         0x0010      /* address (2), value, 2 = write it */
#define M_DMA_SEMAPHORE     0x0060
#define M2D_WAIT_IDLE       0x0110
#define M2D_DMA             0x0180      /* notify, destination, source, semaphore */
#define M2D_DST_FORMAT      0x0200      /* format, linear */
#define M2D_DST_PITCH       0x0214      /* pitch, width, height, address (2) */
#define M2D_SRC_FORMAT      0x0230
#define M2D_SRC_PITCH       0x0244
#define M2D_CLIP_ENABLE     0x0290
#define M2D_ROP             0x02A0
#define M2D_OPERATION       0x02AC
#define M2D_DRAW_SHAPE      0x0580      /* shape, format of the color */
#define M2D_DRAW_COLOR      0x0588
#define M2D_DRAW_POINTS     0x0600      /* x1, y1, x2, y2 */
#define M2D_BLIT_OVERLAP    0x0888
#define M2D_BLIT_DST        0x08B0      /* x, y, width, height */
#define M2D_BLIT_STEP       0x08C0      /* fixed point: fraction, integer of x, then of y */
#define M2D_BLIT_SRC        0x08D0      /* the same; the last one starts */

#define MM_DMA              0x0180      /* notify, source, destination */
#define MM_SRC_LINEAR       0x0200
#define MM_DST_LINEAR       0x021C
#define MM_ADDRESS_HIGH     0x0238      /* source, destination */
#define MM_COPY             0x030C      /* the same, pitches (2), bytes, lines, format, start */
#define MM_FORMAT_BYTES     0x101
#define MM_MAX_LINES        2047

#define SHAPE_RECTANGLES    4
#define OPERATION_COPY      3
#define FORMAT_X8R8G8B8     0xE6
#define FORMAT_R5G6B5       0xE8
#define FORMAT_X1R5G5B5     0xF8

/* Each poll reads a register, about a microsecond */
#define POLLS               300000

static volatile uint8_t *mmio;
static struct nv50_ctx_card card;
static uint32_t area;                   /* in video memory, a multiple of its size */
static uint32_t screen;
static uint32_t vm_base;                /* what is at VM_VRAM, a multiple of VM_SIZE */
static uint32_t ib_put, fence;

static uint32_t push[PUSH_WORDS];
static uint32_t npush;
static uint32_t subchannel;
static int uploading;                   /* since the last time the card was idle */

static struct pci_func function;
static volatile uint8_t test_ram[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));

static uint32_t rd(uint32_t reg)
{
    return *(volatile uint32_t *) (mmio + reg);
}

static void wr(uint32_t reg, uint32_t value)
{
    *(volatile uint32_t *) (mmio + reg) = value;
}

static int wait_reg(uint32_t reg, uint32_t mask, uint32_t value)
{
    for (int i = 0; i < POLLS; i++) {
        if ((rd(reg) & mask) == value)
            return 0;
        io_delay();
    }

    return -ETIMEDOUT;
}

/* The area, once the window is on it */
static uint32_t area_rd(uint32_t offset)
{
    return rd(PRAMIN + offset);
}

static void area_wr(uint32_t offset, uint32_t value)
{
    wr(PRAMIN + offset, value);
}

/* What was written to video memory has got there */
static int flush_writes(void)
{
    wr(BAR_FLUSH, 1);

    return wait_reg(BAR_FLUSH, 2, 0);
}

/* What the processor still keeps of the writes to the screen (they are write-combining) goes out */
static void flush_screen(void)
{
    __asm__ __volatile__ ("lock addl $0, (%%esp)" : : : "memory", "cc");
}

static int flush_tlb(uint32_t engine)
{
    wr(PFB_TLB_FLUSH, (engine << 16) | 1);

    return wait_reg(PFB_TLB_FLUSH, 1, 0);
}

static uint32_t vm_address(uint32_t vram)
{
    return VM_VRAM + (vram - vm_base);
}

/* ---- commands ---- */

static void method(uint32_t m, uint32_t count)
{
    push[npush++] = (count << 18) | (subchannel << 13) | m;
}

static void data(uint32_t value)
{
    push[npush++] = value;
}

/* At most this many submissions are still to be read by the card */
static int wait_pending(uint32_t max)
{
    for (int i = 0; i < POLLS; i++) {
        if (fence - area_rd(AREA_FENCE) <= max)
            return 0;
        io_delay();
    }

    return -ETIMEDOUT;
}

/* Everything asked for is done. The fence is written when PFIFO has passed everything on, then
   PGRAPH has to finish */
static int wait_idle(void)
{
    if (wait_pending(0) || wait_reg(PGRAPH_STATUS, 0xFFFFFFFF, 0))
        return -ETIMEDOUT;
    uploading = 0;

    return rd(PGRAPH_INTR) & PGRAPH_INTR_ERRORS ? -EIO : 0;
}

/* Sends the commands, without waiting for them */
static int send(void)
{
    uint32_t words = AREA_PUSH + ib_put * PUSH_WORDS * 4, entry = AREA_IB + ib_put * 8;

    /* Then the place of these commands is free too */
    if (wait_pending(MAX_PENDING - 1)) {
        npush = 0;
        return -ETIMEDOUT;
    }
    fence++;
    method(M_DMA_SEMAPHORE, 1);
    data(NAME_DMA_ALL);
    method(M_SEMAPHORE, 4);
    data(0);
    data(vm_address(area + AREA_FENCE));
    data(fence);
    data(2);

    flush_screen();
    for (uint32_t i = 0; i < npush; i++)
        area_wr(words + i * 4, push[i]);
    area_wr(entry, vm_address(area + words));
    area_wr(entry + 4, (npush * 4) << 8);
    npush = 0;
    if (flush_writes())
        return -ETIMEDOUT;
    ib_put = (ib_put + 1) % IB_ENTRIES;
    wr(USER(CHANNEL) + USER_IB_PUT, ib_put);

    return 0;
}

/* Sends commands of the 2D class and waits until they are done */
static int submit(void)
{
    int err = 0;

    method(M2D_WAIT_IDLE, 1);
    data(0);
    /* Those of the other class go first */
    if (uploading)
        err = wait_idle();
    if (!err)
        err = send();
    npush = 0;

    return err ? err : wait_idle();
}

/* Where to draw and to copy from, the same */
static void set_surface(uint32_t format, uint32_t vram, uint32_t pitch, uint32_t width, uint32_t height)
{
    static const uint32_t formats[2] = { M2D_DST_FORMAT, M2D_SRC_FORMAT };
    static const uint32_t pitches[2] = { M2D_DST_PITCH, M2D_SRC_PITCH };

    method(M2D_DRAW_SHAPE, 2);
    data(SHAPE_RECTANGLES);
    data(format);
    for (int i = 0; i < 2; i++) {
        method(formats[i], 2);
        data(format);
        data(1);
        method(pitches[i], 5);
        data(pitch);
        data(width);
        data(height);
        data(0);
        data(vm_address(vram));
    }
}

static void add_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    method(M2D_DRAW_COLOR, 1);
    data(color);
    method(M2D_DRAW_POINTS, 4);
    data(x);
    data(y);
    data(x + w);
    data(y + h);
}

/* Copies lines of bytes from ordinary memory. Both addresses are of the channel */
static void add_upload(uint32_t from, uint32_t to, uint32_t pitch, uint32_t bytes, uint32_t lines)
{
    method(MM_ADDRESS_HIGH, 2);
    data(0);
    data(0);
    method(MM_COPY, 8);
    data(from);
    data(to);
    data(pitch);
    data(pitch);
    data(bytes);
    data(lines);
    data(MM_FORMAT_BYTES);
    data(0);
}

static void add_copy(uint32_t sx, uint32_t sy, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h)
{
    method(M2D_WAIT_IDLE, 1);
    data(0);
    method(M2D_BLIT_DST, 4);
    data(dx);
    data(dy);
    data(w);
    data(h);
    method(M2D_BLIT_SRC, 4);
    data(0);
    data(sx);
    data(0);
    data(sy);
}

/* ---- start ---- */

/* A word of video memory; keeps the window where it is, if it can */
static uint32_t vram_rd(uint32_t at)
{
    static uint32_t now;

    if (now != at >> 16 || rd(PBUS_WINDOW) != now) {
        now = at >> 16;
        wr(PBUS_WINDOW, now);
    }

    return rd(PRAMIN + (at & 0xFFFF));
}

/*
 * The processor sees the screen through one of the two apertures of the card (BAR 1 or 3: the
 * BIOS of the ThinkPad W510 seems to use the second), which may go through page tables. So the
 * address says nothing about the place in video memory: it is found by changing a word and
 * looking for it through the window among the registers.
 */
static int find_screen(struct fb *fb, uint32_t vram)
{
    static const uint32_t marks[2][2] = { { 0x5AC3691E, 0x17E8B24D }, { 0xA53C96E1, 0xE8174DB2 } };
    volatile uint32_t *first = (volatile uint32_t *) fb->mem;
    uint32_t last_offset = ALIGN_DOWN(fb->mode.pitch * fb->mode.yres - 4, 4);
    volatile uint32_t *last = (volatile uint32_t *) (fb->mem + last_offset);
    uint32_t old_first = *first, old_last = *last, candidates = 0, candidate = 0;
    int found = 0;

    *first = marks[0][0];
    flush_screen();
    (void) *first;
    for (uint32_t at = fb->phys & 0xFFF; at < vram - last_offset - 4; at += 0x1000) {
        if (vram_rd(at) != marks[0][0])
            continue;
        /* Is it the same memory, and in the same order up to the end? */
        candidates++;
        candidate = at;
        found = 1;
        for (int i = 1; i >= 0; i--) {
            *first = marks[i][0];
            *last = marks[i][1];
            flush_screen();
            (void) *last;
            if (vram_rd(at) != marks[i][0] || vram_rd(at + last_offset) != marks[i][1])
                found = 0;
        }
        if (found) {
            screen = at;
            break;
        }
    }
    *first = old_first;
    *last = old_last;
    flush_screen();
    (void) *last;
    if (!found)
        printk("nv50: %u places like the start of the screen, the last at %08x\n", (unsigned) candidates, candidate);

    return found ? 0 : -ENODEV;
}

/* A place for the area, in the same 512 MiB as the screen */
static int find_area(const struct fb_mode *m, uint32_t vram)
{
    const uint32_t gap = 16u << 20;
    uint32_t start, end, size;

    vm_base = ALIGN_DOWN(screen, VM_SIZE);
    size = ALIGN_DOWN(MIN(vram - vm_base, VM_SIZE), AREA_SIZE);
    start = screen - vm_base;
    end = start + m->pitch * m->yres_virtual;
    if (end > size)
        return -ENOSPC;
    /* Far from the screen, and from the end where the BIOS has its things */
    if (size >= gap && end <= size - gap)
        area = vm_base + size - gap;
    else if (start >= 2 * gap)
        area = vm_base + ALIGN_DOWN(start, AREA_SIZE) - gap;
    else
        return -ENOSPC;

    return 0;
}

static void write_context(uint32_t offset, uint32_t value)
{
    area_wr(AREA_CONTEXT + offset, value);
}

static void add_object(uint32_t name, uint32_t offset, uint32_t engine)
{
    uint32_t hash = 0;

    for (uint32_t n = name; n != 0; n >>= HASH_BITS)
        hash ^= n & ((1u << HASH_BITS) - 1);
    while (area_rd(CH_HASH + hash * 8 + 4) != 0)
        hash = (hash + 1) & ((1u << HASH_BITS) - 1);
    area_wr(CH_HASH + hash * 8, name);
    area_wr(CH_HASH + hash * 8 + 4, (engine << 20) | (offset >> 4));
}

/* A memory object: the whole address space of the channel (1 TiB) */
static void write_dma(uint32_t offset, uint32_t access)
{
    area_wr(offset, 0x7FC0003D | access);
    area_wr(offset + 4, 0xFFFFFFFF);
    area_wr(offset + 8, 0);
    area_wr(offset + 12, 0xFF000000);
}

static int start_pgraph(uint32_t *context_size)
{
    static uint32_t program[NV50_CTX_PROGRAM_MAX];
    int n = nv50_ctx_program(&card, program, NV50_CTX_PROGRAM_MAX, context_size);

    if (n < 0 || *context_size > AREA_TEST - AREA_CONTEXT)
        return -ENOSPC;

    wr(0x40008C, 0x00000004);           /* the engine changes context by itself */
    wr(0x400804, 0xC0000000);
    wr(0x406800, 0xC0000000);
    wr(0x400C04, 0xC0000000);
    wr(0x401800, 0xC0000000);
    wr(0x405018, 0xC0000000);
    wr(0x402000, 0xC0000000);
    for (uint32_t i = 0; i < 16; i++) {
        if (!(card.units & (1u << i)))
            continue;
        if (card.chipset < 0xA0) {
            wr(0x408900 + (i << 12), 0xC0000000);
            wr(0x408E08 + (i << 12), 0xC0000000);
            wr(0x408314 + (i << 12), 0xC0000000);
        } else {
            wr(0x408600 + (i << 11), 0xC0000000);
            wr(0x408708 + (i << 11), 0xC0000000);
            wr(0x40831C + (i << 11), 0xC0000000);
        }
    }
    wr(PGRAPH_TRAP, 0xFFFFFFFF);
    wr(0x400138, 0xFFFFFFFF);
    wr(PGRAPH_INTR, 0xFFFFFFFF);
    wr(0x40013C, 0xFFFFFFFF);
    wr(PGRAPH_FIFO, 0x00010001);

    wr(PGRAPH_CTX_INDEX, 0);
    for (int i = 0; i < n; i++)
        wr(PGRAPH_CTX_UPLOAD, program[i]);
    wr(0x400824, 0);
    wr(0x400828, 0);
    wr(0x40082C, 0);
    wr(0x400830, 0);
    wr(PGRAPH_CTX_CURRENT, 0);
    wr(0x400330, 0);

    if (card.chipset < 0xA0) {
        wr(0x402CA8, 0x00000800);
    } else if (card.chipset == 0xA0) {
        wr(0x402CA8, 0x00000802);
    } else {
        wr(0x402CC0, 0x00000000);
        wr(0x402CA8, 0x00000002);
    }
    for (uint32_t i = 0; i < 32; i++)
        wr(0x402C20 + i * 4, 0);

    return 0;
}

/* Whether the card reads ordinary memory, and how it is mapped for it */
enum { NO_UPLOADS, UPLOADS_READ_ONLY, UPLOADS_WRITABLE };

/* Pages of ordinary memory, present, kept coherent with the caches of the processor */
static void map_ram(uint32_t address, uintptr_t phys, uint32_t size, int uploads)
{
    uint32_t flags = (2 << 4) | 1 | (uploads == UPLOADS_READ_ONLY ? 1 << 3 : 0);
    uint32_t entry = AREA_RAM_TABLE + (address - VM_RAM) / PAGE_SIZE * 8;

    for (uint32_t i = 0; i < size; i += PAGE_SIZE, entry += 8)
        area_wr(entry, (phys + i) | flags);
}

static void write_channel(struct fb *fb, uint32_t context_size, uint32_t vram, int uploads)
{
    uint32_t pages = MIN(vram - vm_base, VM_SIZE) >> 16;

    for (uint32_t i = 0; i < AREA_CONTEXT + context_size; i += 4)
        area_wr(i, 0);

    area_wr(CH_ID, CHANNEL);
    area_wr(CH_RAMFC, (area + AREA_RAMFC) >> 8);
    area_wr(CH_PGRAPH, 0x00190000);
    area_wr(CH_PGRAPH + 4, area + AREA_CONTEXT + context_size - 1);
    area_wr(CH_PGRAPH + 8, area + AREA_CONTEXT);

    for (uint32_t i = 0; i < 2048; i++)
        area_wr(CH_PAGE_DIR + i * 8 + 4, 0xDEADCAFE);
    area_wr(CH_PAGE_DIR + VM_VRAM / VM_SIZE * 8, (area + AREA_PAGE_TABLE) | 1);
    area_wr(CH_PAGE_DIR + VM_VRAM / VM_SIZE * 8 + 4, 0);
    /* Blocks of 128 pages, all with the address of the first */
    for (uint32_t i = 0; i < ALIGN_DOWN(pages, 128); i++)
        area_wr(AREA_PAGE_TABLE + i * 8, (vm_base + (ALIGN_DOWN(i, 128) << 16)) | (7 << 7) | 1);

    if (uploads) {
        /* A table of pages of 4 KiB, for 32 MiB */
        area_wr(CH_PAGE_DIR + VM_RAM / VM_SIZE * 8, (area + AREA_RAM_TABLE) | 0x60 | 3);
        area_wr(CH_PAGE_DIR + VM_RAM / VM_SIZE * 8 + 4, 0);
        map_ram(VM_RAM, virt_to_phys((const void *) test_ram), sizeof(test_ram), uploads);
        map_ram(VM_SHADOW, virt_to_phys(fb->shadow), fb->shadow_size, uploads);
    }

    write_dma(CH_DMA_ALL, 0x00080000);
    write_dma(CH_DMA_PUSH, 0x00040000);
    /* This one is video memory without page tables */
    area_wr(CH_DMA_NOTIFY, 0x0019003D);
    area_wr(CH_DMA_NOTIFY + 4, area + AREA_NOTIFY + 31);
    area_wr(CH_DMA_NOTIFY + 8, area + AREA_NOTIFY);
    area_wr(CH_2D, CLASS_2D);
    area_wr(CH_M2MF, CLASS_M2MF);
    add_object(NAME_DMA_ALL, CH_DMA_ALL, 0);
    add_object(NAME_DMA_NOTIFY, CH_DMA_NOTIFY, 0);
    add_object(NAME_2D, CH_2D, 1);
    add_object(NAME_M2MF, CH_M2MF, 1);

    area_wr(AREA_RAMFC + 0x3C, 0x403F6078);
    area_wr(AREA_RAMFC + 0x44, 0x01003FFF);
    area_wr(AREA_RAMFC + 0x48, CH_DMA_PUSH >> 4);
    area_wr(AREA_RAMFC + 0x50, vm_address(area + AREA_IB));
    area_wr(AREA_RAMFC + 0x54, IB_ORDER << 16);
    area_wr(AREA_RAMFC + 0x60, 0x7FFFFFFF);
    area_wr(AREA_RAMFC + 0x7C, 0x30000001);
    area_wr(AREA_RAMFC + 0x80, ((HASH_BITS - 9) << 27) | (4 << 24) | (CH_HASH >> 4));
    area_wr(AREA_RAMFC + 0x88, (area + AREA_CACHE) >> 10);
    area_wr(AREA_RAMFC + 0x98, area >> 12);

    nv50_ctx_values(&card, write_context);
    area_wr(AREA_LIST, CHANNEL);
}

static void start_pfifo(void)
{
    wr(0x00250C, 0x6F3CFC34);
    wr(0x002044, 0x01003FFF);
    wr(PFIFO_INTR, 0xFFFFFFFF);
    for (uint32_t i = 0; i < 128; i++)
        wr(PFIFO_CHANNEL(i), 0);
    wr(PFIFO_PUSH, 1);
    wr(PFIFO_PULL, 1);
    wr(PFIFO_CACHES, 1);
    wr(PFIFO_CHANNEL(CHANNEL), 0x80000000 | ((area + AREA_RAMFC) >> 8));
    wr(PFIFO_LIST_ADDRESS, (area + AREA_LIST) >> 12);
    wr(PFIFO_LIST_COUNT, 1);
    wr(PFIFO_CACHES, 0x101);
}

/* A square on a surface of its own, moved over itself: every pixel must be the expected one */
#define TEST_SIZE   64
#define TEST_BACK   0x00102030
#define TEST_FRONT  0x00A5C33C
static int self_test(void)
{
    uint32_t wrong = 0;
    int err;

    set_surface(FORMAT_X8R8G8B8, area + AREA_TEST, TEST_SIZE * 4, TEST_SIZE, TEST_SIZE);
    add_fill(0, 0, TEST_SIZE, TEST_SIZE, TEST_BACK);
    add_fill(8, 8, 16, 16, TEST_FRONT);
    add_copy(8, 8, 13, 11, 16, 16);
    err = submit();
    if (err)
        return err;
    for (uint32_t y = 0; y < TEST_SIZE; y++)
        for (uint32_t x = 0; x < TEST_SIZE; x++) {
            int in = (x >= 8 && x < 24 && y >= 8 && y < 24) || (x >= 13 && x < 29 && y >= 11 && y < 27);
            uint32_t pixel = area_rd(AREA_TEST + (y * TEST_SIZE + x) * 4) & 0xFFFFFF;

            wrong += pixel != (in ? TEST_FRONT : TEST_BACK);
        }
    if (wrong != 0)
        printk("nv50: %u wrong pixels out of %u\n", (unsigned) wrong, TEST_SIZE * TEST_SIZE);

    return wrong ? -EIO : 0;
}

/* The card reads what the processor has just written, twice, because it could remember */
static int upload_test(void)
{
    enum { PITCH = 64, LINES = PAGE_SIZE / PITCH, SKIP = 3, BYTES = 53 };
    uint32_t wrong = 0;
    int err;

    subchannel = SUBCHANNEL_M2MF;
    method(M_OBJECT, 1);
    data(NAME_M2MF);
    method(MM_DMA, 3);
    /* It writes there after every copy, also if nobody asks */
    data(NAME_DMA_NOTIFY);
    data(NAME_DMA_ALL);
    data(NAME_DMA_ALL);
    method(MM_SRC_LINEAR, 1);
    data(1);
    method(MM_DST_LINEAR, 1);
    data(1);
    err = send();
    for (uint32_t turn = 0; !err && turn < 2; turn++) {
        for (uint32_t i = 0; i < PAGE_SIZE; i += 4)
            area_wr(AREA_TEST + i, 0xEEEEEEEE);
        for (uint32_t i = 0; i < PAGE_SIZE; i++)
            test_ram[i] = (uint8_t) (i * 7 + i / 256 + turn * 99);
        add_upload(VM_RAM + SKIP, vm_address(area + AREA_TEST) + SKIP, PITCH, BYTES, LINES);
        err = flush_writes();
        if (!err)
            err = send();
        if (!err)
            err = wait_idle();
        for (uint32_t i = 0; !err && i < PAGE_SIZE; i++) {
            uint32_t x = i % PITCH, byte = (area_rd(AREA_TEST + (i & ~3u)) >> (i % 4 * 8)) & 0xFF;

            wrong += byte != (x >= SKIP && x < SKIP + BYTES ? test_ram[i] : 0xEE);
        }
    }
    npush = 0;
    subchannel = SUBCHANNEL_2D;
    if (wrong != 0)
        printk("nv50: %u wrong bytes from memory\n", (unsigned) wrong);

    return err ? err : wrong ? -EIO : 0;
}

/* All there is to know, on a machine where the screen may be the only way to see it */
static void report(const char *what, int err)
{
    printk("nv50: %s: error %d\n", what, -err);
    printk("nv50: PFIFO intr %08x caches %08x channel %08x list %08x, IB get %u put %u, fence %u of %u\n",
           rd(PFIFO_INTR), rd(PFIFO_CACHES), rd(PFIFO_CHANNEL(CHANNEL)), rd(PFIFO_LIST_COUNT),
           (unsigned) rd(USER(CHANNEL) + USER_IB_GET), (unsigned) rd(USER(CHANNEL) + USER_IB_PUT),
           (unsigned) area_rd(AREA_FENCE), (unsigned) fence);
    printk("nv50: PGRAPH intr %08x trap %08x data error %08x status %08x address %08x value %08x\n",
           rd(PGRAPH_INTR), rd(PGRAPH_TRAP), rd(PGRAPH_DATA_ERROR), rd(PGRAPH_STATUS),
           rd(PGRAPH_TRAP_ADDRESS), rd(PGRAPH_TRAP_VALUE));
    printk("nv50: context status %08x current %08x\n", rd(PGRAPH_CTX_STATUS), rd(PGRAPH_CTX_CURRENT));
    if (rd(PGRAPH_TRAP) & 2)
        printk("nv50: copy trap %08x: %08x %08x %08x %08x\n", rd(PGRAPH_M2MF_TRAP), rd(PGRAPH_M2MF_TRAP + 4),
               rd(PGRAPH_M2MF_TRAP + 8), rd(PGRAPH_M2MF_TRAP + 12), rd(PGRAPH_M2MF_TRAP + 16));
    if (rd(PFB_TRAP_INDEX) & 0x80000000) {
        uint32_t index = rd(PFB_TRAP_INDEX) & 0x00FFFFFF;

        printk("nv50: memory fault:");
        for (uint32_t i = 0; i < 6; i++) {
            wr(PFB_TRAP_INDEX, index | (i << 24));
            printk(" %08x", rd(PFB_TRAP_DATA));
        }
        printk("\n");
        wr(PFB_TRAP_INDEX, index | 0x80000000);
    }
}

static void nv50_stop(struct fb *fb)
{
    uint32_t flags = irq_save();

    (void) fb;
    /* What it is still reading; after an error there is no hope */
    if (uploading && (rd(PGRAPH_INTR) & PGRAPH_INTR_ERRORS) == 0) {
        uint32_t window = rd(PBUS_WINDOW);

        wr(PBUS_WINDOW, area >> 16);
        wait_idle();
        wr(PBUS_WINDOW, window);
    }
    uploading = 0;
    wr(PFIFO_CACHES, 0);
    wr(PFIFO_PULL, 0);
    wr(PFIFO_PUSH, 0);
    wr(PFIFO_CHANNEL(CHANNEL), 0);
    wr(PGRAPH_FIFO, 0);
    irq_restore(flags);
}

static uint32_t screen_format(const struct fb_mode *m)
{
    return m->bpp == 32 ? FORMAT_X8R8G8B8 : m->bpp == 16 ? FORMAT_R5G6B5 : m->bpp == 15 ? FORMAT_X1R5G5B5 : 0;
}

static int start(struct fb *fb, int uploads)
{
    const struct fb_mode *m = &fb->mode;
    uint32_t flags, window, size = rd(PFB_VRAM_SIZE), vram, context_size;
    const char *step = "can't find the screen in video memory";
    int err;

    if (screen_format(m) == 0 || m->pitch % 64 != 0) {
        printk("nv50: can't draw with %u bits per pixel and lines of %u bytes\n", (unsigned) m->bpp,
               (unsigned) m->pitch);
        return -EINVAL;
    }
    /* The lowest byte is the part above 4 GiB */
    vram = size & 0xFF ? 0xFFFFFF00 : size & 0xFFFFFF00;
    if (vram < 128u << 20) {
        printk("nv50: too little video memory (register %08x)\n", size);
        return -ENODEV;
    }

    flags = irq_save();
    window = rd(PBUS_WINDOW);
    printk("nv50: chip %02x, %u MiB, apertures: channel %08x, BAR 1 %08x, BAR 3 %08x\n",
           (unsigned) card.chipset, (unsigned) (vram >> 20), rd(PBUS_BAR_CHANNEL), rd(PBUS_BAR1), rd(PBUS_BAR3));
    err = find_screen(fb, vram);
    if (!err) {
        step = "no room in video memory";
        err = find_area(m, vram);
    }
    if (err) {
        printk("nv50: %s: error %d, screen %08x\n", step, -err, screen);
        goto out;
    }

    step = "can't prepare the channel";
    wr(PMC_INTR_EN, 0);
    wr(PMC_ENABLE, rd(PMC_ENABLE) & ~(PMC_PFIFO | PMC_PGRAPH));
    (void) rd(PMC_ENABLE);
    wr(PMC_ENABLE, rd(PMC_ENABLE) | PMC_PFIFO | PMC_PGRAPH);
    (void) rd(PMC_ENABLE);
    /* Without this it doesn't tell which address was wrong */
    wr(PFB_TRAP_INDEX, card.chipset > 0xA0 ? 0x000D0FFF : 0x001D07FF);
    if (uploads)
        wr(PFB_SCRATCH, virt_to_phys((const void *) test_ram) >> 8);
    card.units = rd(PUNITS);
    card.gddr5 = (rd(PFB_VRAM_KIND) & 7) == 4;
    printk("nv50: units %08x, screen at %08x, channel at %08x\n", card.units, screen, area);

    wr(PBUS_WINDOW, area >> 16);
    err = start_pgraph(&context_size);
    if (err) {
        printk("nv50: no room for the context (%u bytes)\n", (unsigned) context_size);
        goto out;
    }
    write_channel(fb, context_size, vram, uploads);
    err = area_rd(CH_ID) != CHANNEL || area_rd(CH_2D) != CLASS_2D ? -EIO : flush_writes();
    if (!err)
        err = flush_tlb(ENGINE_PFIFO);
    if (!err)
        err = flush_tlb(ENGINE_PGRAPH);
    if (err) {
        report(step, err);
        goto out;
    }
    ib_put = fence = npush = 0;
    uploading = 0;
    subchannel = SUBCHANNEL_2D;
    start_pfifo();

    step = "no answer to the first commands";
    method(M_OBJECT, 1);
    data(NAME_2D);
    method(M2D_DMA, 4);
    for (int i = 0; i < 4; i++)
        data(NAME_DMA_ALL);
    method(M2D_CLIP_ENABLE, 1);
    data(0);
    method(M2D_BLIT_OVERLAP, 1);
    data(1);
    method(M2D_OPERATION, 1);
    data(OPERATION_COPY);
    method(M2D_ROP, 1);
    data(0x55);
    method(M2D_BLIT_STEP, 4);
    data(0);
    data(1);
    data(0);
    data(1);
    err = submit();
    if (!err) {
        step = "self test";
        err = self_test();
    }
    if (!err && uploads) {
        step = "self test of uploads";
        err = upload_test();
    }
    if (!err) {
        step = "screen";
        set_surface(screen_format(m), screen, m->pitch, m->xres, m->yres_virtual);
        err = submit();
    }
    if (err) {
        report(step, err);
        nv50_stop(fb);
    }
out:
    wr(PBUS_WINDOW, window);
    irq_restore(flags);

    return err;
}

static int nv50_start(struct fb *fb)
{
    static const char *const how[] = { "without uploads", "", "with writable memory" };
    int can = fb->shadow != NULL && fb->shadow_size <= VM_RAM + VM_RAM_SIZE - VM_SHADOW;
    int uploads = can ? UPLOADS_READ_ONLY : NO_UPLOADS, err;

    /* So that it can read memory by itself */
    if (uploads)
        pci_func_write_word(&function, PCI_COMMAND,
                            (uint16_t) (pci_func_read(&function, PCI_COMMAND) | PCI_CMD_MASTER));
    err = start(fb, uploads);
    while (uploads != NO_UPLOADS && (err == -EIO || err == -ETIMEDOUT)) {
        uploads = uploads == UPLOADS_READ_ONLY ? UPLOADS_WRITABLE : NO_UPLOADS;
        printk("nv50: again, %s\n", how[uploads]);
        err = start(fb, uploads);
    }
    fb->uploads = !err && uploads;

    return err;
}

/* ---- drawing ---- */

static int run(void)
{
    uint32_t window = rd(PBUS_WINDOW);
    int err;

    wr(PBUS_WINDOW, area >> 16);
    err = submit();
    if (err)
        report("drawing", err);
    wr(PBUS_WINDOW, window);

    return err;
}

static int nv50_fill(struct fb *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    (void) fb;
    add_fill(x, y, w, h, color);

    return run();
}

static int nv50_copy(struct fb *fb, uint32_t sx, uint32_t sy, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h)
{
    (void) fb;
    add_copy(sx, sy, dx, dy, w, h);

    return run();
}

static int nv50_upload(struct fb *fb, const struct fb_rect *rects, size_t n)
{
    uint32_t window = rd(PBUS_WINDOW), pitch = fb->mode.pitch, bytes = (fb->mode.bpp + 7) / 8;
    int err = 0;

    wr(PBUS_WINDOW, area >> 16);
    /* What the processor wrote in the shadow goes before the command, as every write to memory */
    subchannel = SUBCHANNEL_M2MF;
    uploading = 1;
    for (size_t i = 0, queued = 0; !err && i < n; i++) {
        uint32_t done = 0;

        while (!err && done < rects[i].height) {
            uint32_t lines = MIN(rects[i].height - done, MM_MAX_LINES);
            uint32_t offset = (rects[i].y + done) * pitch + rects[i].x * bytes;

            add_upload(VM_SHADOW + offset, vm_address(screen + offset), pitch, rects[i].width * bytes, lines);
            done += lines;
            if (++queued == UPLOAD_RECTS || (i == n - 1 && done == rects[i].height)) {
                err = send();
                queued = 0;
            }
        }
    }
    if (!err && (rd(PGRAPH_INTR) & PGRAPH_INTR_ERRORS))
        err = -EIO;
    if (err)
        report("upload", err);
    npush = 0;
    subchannel = SUBCHANNEL_2D;
    wr(PBUS_WINDOW, window);

    return err;
}

static int nv50_timing(struct fb *fb, struct fb_timing *t)
{
    (void) fb;
    for (int head = 0; head < 2; head++) {
        uint32_t end = rd(HEAD(head, HEAD_BLANK_END)), start = rd(HEAD(head, HEAD_BLANK_START));
        uint32_t total = rd(HEAD(head, HEAD_TOTAL)), hz;

        t->khz = rd(HEAD(head, HEAD_CLOCK)) & 0x3FFFFF;
        t->xres = (start & 0xFFFF) - (end & 0xFFFF);
        t->yres = (start >> 16) - (end >> 16);
        t->xtotal = total & 0xFFFF;
        t->ytotal = total >> 16;
        if (t->xres < 640 || t->xres >= t->xtotal || t->yres < 400 || t->yres >= t->ytotal)
            continue;
        hz = t->khz * 1000 / t->xtotal / t->ytotal;
        if (hz >= 20 && hz <= 250)
            return 0;
    }
    memset(t, 0, sizeof(*t));

    return -ENODEV;
}

static const struct fb_accel nv50_accel = {
    .name = "nv50",
    .start = nv50_start,
    .stop = nv50_stop,
    .fill = nv50_fill,
    .copy = nv50_copy,
    .upload = nv50_upload,
    .timing = nv50_timing,
};

static void attach(const struct pci_func *f, void *arg)
{
    struct fb *fb = arg;
    uint32_t bar0 = pci_func_read(f, BAR0_OFFSET);
    uint32_t chipset;

    if (f->vendor_id != VENDOR_NVIDIA || fb->accel != NULL)
        return;
    if ((bar0 & 1) || (bar0 & ~0xFu) == 0) {
        printk("nv50: no registers (BAR 0 is %08x)\n", bar0);
        return;
    }
    if (mmio == NULL)
        mmio = vmm_map_mmio(bar0 & ~0xFu, MMIO_SIZE);
    if (mmio == NULL) {
        printk("nv50: no room for the registers\n");
        return;
    }
    chipset = (rd(PMC_BOOT_0) >> 20) & 0x1FF;
    switch (chipset) {
    case 0x84: case 0x86: case 0x92: case 0x94: case 0x96: case 0x98:
    case 0xA0: case 0xA3: case 0xA5: case 0xA8:
        break;
    default:
        printk("nv50: chip %02x is not supported\n", (unsigned) chipset);
        return;
    }
    card.chipset = chipset;
    function = *f;
    /* The one of the ThinkPad W510. Others may work as well, but nobody has seen it, and a card
       that gets stuck in /etc/rc leaves a computer that doesn't start */
    fb->accel_tested = chipset == 0xA5;
    /* Whether the screen is on this card is only known by start, which looks for it */
    fb->accel = &nv50_accel;
}

void nv50_probe(struct fb *fb)
{
    pci_find_class(PCI_CLASS_DISPLAY, 0x00, attach, fb);
    pci_find_class(PCI_CLASS_DISPLAY, 0x02, attach, fb);
}
