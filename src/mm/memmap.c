#include <mm/memmap.h>
#include <mm/vmm.h>
#include <drivers/rtc.h>
#include <libs/string.h>

/* Physical addresses, from init/include/macro.s and init/mbr/mbr.s */
#define MAP_USED        0x0FFCu
#define MAP_START       0x1000u
#define MAP_MAX         128
#define BOOT_SECTOR     0x0600u

#define TYPE_RAM        1
#define END_32          0x100000000ull

struct entry {
    uint64_t base, length;
    uint32_t type;
    uint32_t attributes;
} __packed;

static struct entry map[MAP_MAX];
static int nentries;
static uint8_t boot_record[BOOT_RECORD_SIZE + 1];

uint32_t memmap_init(void)
{
    uint32_t used = *(volatile uint16_t *) phys_to_virt(MAP_USED);
    const uint8_t *sector = phys_to_virt(BOOT_SECTOR);
    uint64_t top = 0;

    if (sector[510] == 0x55 && sector[511] == 0xAA) {
        memcpy(boot_record, sector + BOOT_RECORD_OFFSET, BOOT_RECORD_SIZE);
        boot_record[BOOT_RECORD_SIZE] = 1;
    }
    if (used > MAP_START && used <= MAP_START + sizeof(map) && (used - MAP_START) % sizeof(map[0]) == 0) {
        nentries = (int) ((used - MAP_START) / sizeof(map[0]));
        memcpy(map, phys_to_virt(MAP_START), (size_t) nentries * sizeof(map[0]));
    }
    for (int i = 0; i < nentries; i++)
        if (map[i].type == TYPE_RAM && map[i].base < END_32)
            top = MAX(top, MIN(map[i].base + map[i].length, END_32 - 0x400000));
    /* A BIOS without the call, which is older than any with registers that mean something else here */
    if (top <= 0x100000) {
        nentries = 1;
        map[0].base = 0;
        map[0].length = top = cmos_memory_size();
        map[0].type = TYPE_RAM;
    }

    return (uint32_t) top;
}

uint32_t memmap_total(void)
{
    uint64_t sum = 0;

    for (int i = 0; i < nentries; i++)
        if (map[i].type == TYPE_RAM)
            sum += map[i].length;

    /* What the BIOS keeps for itself is less than one */
    return (uint32_t) ((sum + 0xFFFFF) >> 20);
}

void memmap_for_each(int usable, void (*fn)(uint32_t start, uint32_t end))
{
    for (int i = 0; i < nentries; i++)
        if ((map[i].type == TYPE_RAM) == !!usable && map[i].base < END_32 && map[i].length > 0)
            fn((uint32_t) map[i].base, (uint32_t) MIN(map[i].base + map[i].length, END_32 - 1));
}

const uint8_t *memmap_boot_record(void)
{
    return boot_record[BOOT_RECORD_SIZE] ? boot_record : NULL;
}
