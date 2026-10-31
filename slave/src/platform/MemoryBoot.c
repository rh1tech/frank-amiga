// Boot-time setup of the Amiga memory map (Memory.c). Kept apart from
// Memory.c, whose code is copied to SRAM (src/ld/default_text_excludes.incl):
// this runs once, so it stays in flash.

#include "Memory.h"
#include "psram.h"
#ifdef FRANK_PARALLEL
#include "../parallel.h"
#endif
#include "../omega/Expansion.h"
#include "../omega/Machine.h"
#if OMEGA_RTG
#include "../omega/Picasso2.h"
#endif
#include "hardware/regs/addressmap.h"
#include "hardware/timer.h"
#include <string.h>
#include <stdint.h>
#include <stdio.h>

// Memory.c's state.
extern uint8_t *chip_ram;
uint8_t *chip_bank[CHIP_BANKS];
uint8_t *fast_bank[FAST_RAM_BANKS];
#ifdef CHIP_BANK_PROFILE
uint32_t chip_bank_hits[CHIP_BANKS];
#endif
extern const uint8_t *rom_base;
extern uint32_t rom_size;
extern const uint8_t *chip_fetch_page[];
#if OMEGA_FAST_RAM
extern uint32_t fast_ram_size;
#else
static uint32_t fast_ram_size;          // no Fast RAM board: stays 0
#endif
#if OMEGA_RTG
extern uint32_t vram_from;
#else
static uint32_t vram_from;              // no RTG card: unused
#endif

// frank-amiga: an extended ROM at 0xE00000-0xE7FFFF (AROS splits its
// Kickstart in two 512 KB halves), or NULL.
const uint8_t *ext_rom_base;
static void memory_map_pages(void);

void memory_set_ext_rom(const uint8_t *data) {
    ext_rom_base = data;
    memory_map_pages();
}

// frank-amiga: chip RAM banks. The first CHIP_SRAM_BANKS 64 KB banks live in
// SRAM, the rest in PSRAM at their usual place.
#ifndef CHIP_SRAM_BANKS
#define CHIP_SRAM_BANKS 0u
#endif
#if CHIP_SRAM_BANKS
static uint8_t sram_chip[CHIP_SRAM_BANKS][0x10000] __attribute__((aligned(4)));
static uint8_t sram_owner[CHIP_SRAM_BANKS];
#endif
uint32_t chip_ram_size = 0x80000u;
static uint32_t slow_bytes = 0x80000u;

void memory_configure(uint32_t chip_bytes, uint32_t slow) {
    if (chip_bytes == 0x80000u || chip_bytes == 0x100000u || chip_bytes == 0x200000u)
        chip_ram_size = chip_bytes;
    slow_bytes = slow <= 0x100000u ? slow : 0x100000u;
}

// Banks past the chip RAM size are the same memory again (Agnus does not
// decode the higher address lines).
#define CHIP_REAL_BANKS (chip_ram_size >> CHIP_BANK_SHIFT)
static void bank_alias(uint32_t bank, uint8_t *mem) {
    for (uint32_t b = bank; b < CHIP_BANKS; b += CHIP_REAL_BANKS) {
        chip_bank[b] = mem;
        chip_fetch_page[b] = mem;
        cpu_ram_page[b] = mem;
    }
}

static void memory_init_banks(void) {
    for (uint32_t b = 0; b < CHIP_BANKS; ++b)
        chip_bank[b] = chip_ram + ((b % CHIP_REAL_BANKS) << CHIP_BANK_SHIFT);
    for (uint32_t b = 0; b < FAST_RAM_BANKS; ++b) {
        fast_bank[b] = chip_ram + 0x200000u + (b << CHIP_BANK_SHIFT);
    }
    for (uint32_t b = 0; b < CHIP_BANKS + FAST_RAM_BANKS; ++b)
        cpu_page_heat[b] = 0;
#ifndef CHIP_SRAM_FIRST
#define CHIP_SRAM_FIRST 0u
#endif
#if CHIP_SRAM_BANKS
    for (uint32_t b = 0; b < CHIP_SRAM_BANKS; ++b) {
        bank_alias(CHIP_SRAM_FIRST + b, sram_chip[b]);
        sram_owner[b] = (uint8_t)(CHIP_SRAM_FIRST + b);
    }
#endif
}

#if CHIP_SRAM_BANKS
static uint8_t *page_home(uint32_t page) {
    if (page < CHIP_BANKS)
        return chip_ram + (page << CHIP_BANK_SHIFT);
    return chip_ram + 0x200000u + ((page - CHIP_BANKS) << CHIP_BANK_SHIFT);
}

static void page_map(uint32_t page, uint8_t *memory) {
    if (page < CHIP_BANKS) {
        bank_alias(page, memory);
    } else {
        const uint32_t fast_page = page - CHIP_BANKS;
        fast_bank[fast_page] = memory;
        chip_fetch_page[0x20u + fast_page] = memory;
        cpu_ram_page[0x20u + fast_page] = memory;
    }
}

/* Promote a 64 KB chip or Fast RAM page into SRAM. Core 0 only, between
 * slices; the victim's current contents are written back to PSRAM. */
static void bank_swap(uint32_t slot, uint32_t page) {
    const uint32_t victim = sram_owner[slot];
    uint8_t *victim_home = page_home(victim);
    uint8_t *bank_home = page_home(page);
    memcpy(victim_home, sram_chip[slot], 0x10000u);
    memcpy(sram_chip[slot], bank_home, 0x10000u);
    page_map(victim, victim_home);
    page_map(page, sram_chip[slot]);
    sram_owner[slot] = (uint8_t)page;
}
#endif

/* Heat includes the CPU's PC/SP and Fast RAM data accesses, plus chipset DMA.
 * Every BANK_PERIOD frames the hottest PSRAM page may replace an SRAM page. */
#define BANK_PERIOD 16u
static uint32_t bank_heat[CHIP_BANKS + FAST_RAM_BANKS];
uint32_t chip_bank_swaps, chip_bank_swap_us_max, chip_bank_swap_us_total;
/* The last swaps (SWD): newcomer << 24 | victim << 16 | their heats >> 12. */
uint32_t chip_bank_swap_log[16];

void chip_bank_sample(const uint32_t *addrs, const uint32_t *weights, int n) {
#if CHIP_SRAM_BANKS
    static uint32_t frames;
    static uint32_t cpu_heat_last[CHIP_BANKS + FAST_RAM_BANKS];
    for (int i = 0; i < n; ++i) {
        const uint32_t address = addrs[i];
        uint32_t page;
        if (fast_ram_size >= FAST_RAM_BYTES &&
            address >= 0x200000u && address < 0x400000u) {
            page = CHIP_BANKS + ((address - 0x200000u) >> CHIP_BANK_SHIFT);
        } else {
            page = ((address & CHIPTOP) >> CHIP_BANK_SHIFT) % CHIP_REAL_BANKS;
        }
        bank_heat[page] += weights[i];
    }
    const uint32_t heat_end = CHIP_BANKS +
        (fast_ram_size >= FAST_RAM_BYTES ? FAST_RAM_BANKS : 0u);
    for (uint32_t b = 0; b < heat_end; ++b) {
        const uint32_t heat = cpu_page_heat[b];
        const uint32_t page = b < CHIP_BANKS ? b % CHIP_REAL_BANKS : b;
        bank_heat[page] += heat - cpu_heat_last[b];
        cpu_heat_last[b] = heat;
    }
    if (++frames < BANK_PERIOD)
        return;
    frames = 0;
    uint32_t hot = 0, hot_heat = 0, cool_slot = 0, cool_heat = ~0u;
    const uint32_t page_end = CHIP_BANKS +
        (fast_ram_size >= FAST_RAM_BYTES ? FAST_RAM_BANKS : 0u);
    for (uint32_t b = 0; b < page_end; ++b) {
        if (b < CHIP_BANKS && b >= CHIP_REAL_BANKS)
            continue;
        bool in_sram = false;
        for (uint32_t s = 0; s < CHIP_SRAM_BANKS; ++s) {
            if (sram_owner[s] == b) {
                in_sram = true;
                if (bank_heat[b] < cool_heat) { cool_heat = bank_heat[b]; cool_slot = s; }
            }
        }
        if (!in_sram && bank_heat[b] > hot_heat) { hot_heat = bank_heat[b]; hot = b; }
    }
    /* Hysteresis: only when the newcomer is clearly hotter. A swap stops
     * the CPU for ~5.5 ms (two 64 KB copies through PSRAM), about what
     * 50,000 PSRAM accesses cost: worth it only for a page used much more
     * (Roots swapped every few seconds between pages of equal use). */
    if (hot_heat > 2u * cool_heat + 2048u * BANK_PERIOD) {
#ifdef FRANK_PARALLEL
        /* The CPU reads through the page tables: stop it before remapping. */
        if (par_stop(false)) {
            const uint32_t t0 = timer_hw->timerawl;
            chip_bank_swap_log[chip_bank_swaps % 16u] = hot << 24 | (uint32_t)sram_owner[cool_slot] << 16 |
                (hot_heat >> 12 > 255u ? 255u : hot_heat >> 12) << 8 |
                (cool_heat >> 12 > 255u ? 255u : cool_heat >> 12);
            bank_swap(cool_slot, hot);
            const uint32_t us = timer_hw->timerawl - t0;
            if (us > chip_bank_swap_us_max) chip_bank_swap_us_max = us;
            chip_bank_swap_us_total += us;
            chip_bank_swaps++;
            par_resume();
        }
#else
        bank_swap(cool_slot, hot);
        chip_bank_swaps++;
#endif
    }
    for (uint32_t b = 0; b < page_end; ++b)
        bank_heat[b] >>= 1;             /* decay: recent frames count most */
#else
    (void)addrs; (void)weights; (void)n;
#endif
}

#define PAGE_SHIFT 16
#define PAGE_COUNT (0x1000000u >> PAGE_SHIFT)

// One entry per 64 KB page: chip RAM, Fast RAM, the ROM with its 256 KB
// mirror, or NULL (see fetch_ptr() in Memory.c).
static void memory_map_pages(void) {
    for (uint32_t p = 0; p < PAGE_COUNT; ++p) {
        const uint32_t a = p << PAGE_SHIFT;
        const uint8_t *mem = NULL;
        uint8_t *ram = NULL;
        if (a <= CHIPTOP) {
            mem = ram = chip_bank[a >> CHIP_BANK_SHIFT];
        } else if (a - 0xC00000u < slow_ram_size) {
            mem = ram = slow_ram + (a - 0xC00000u);
        } else if (a - 0x200000u < fast_ram_size) {
            const uint32_t offset = a - 0x200000u;
            mem = ram = offset < FAST_RAM_BYTES
                ? fast_bank[offset >> CHIP_BANK_SHIFT]
                : chip_ram + a;
#if OMEGA_RTG
            if (a >= vram_from)
                ram = NULL;     // the card's VRAM: writes are watched
#endif
        } else if (a >= 0xE00000u && a < 0xE80000u && ext_rom_base) {
            mem = ext_rom_base + (a - 0xE00000u);
        } else if (a >= 0xF80000u && rom_base) {
            uint32_t offset = a - 0xF80000u;
            if (rom_size <= 0x40000u) offset &= 0x3FFFFu;
            mem = rom_base + offset;
        }
        chip_fetch_page[p] = mem;
        cpu_ram_page[p] = ram;
    }
}

void memory_init(void) {
    chip_ram  = (uint8_t *)(BOARD_CHIPRAM_BASE + PSRAM_CHIPRAM_OFFSET);
    slow_ram  = chip_ram + BOARD_MAP_SLOW_RAM_OFFSET;
    slow_ram_size = slow_bytes;
    memory_init_banks();
    printf("Memory: %lu KB chip, %lu KB slow\n", (unsigned long)(chip_ram_size >> 10),
           (unsigned long)(slow_ram_size >> 10));

    // ROM lives in flash; the user must place the Kickstart binary at
    // flash offset 0x200000 (i.e. absolute address ROM_FLASH_BASE).
    rom_base = (const uint8_t *)ROM_FLASH_BASE;
    rom_size = ROM_SIZE;

    // Validate ROM presence: first byte of a valid Kickstart is 0x11
    if (rom_base[0] != 0x11) {
        // ROM not found – ROM region will return 0 / open bus
        rom_base = NULL;
        rom_size = 0;
        printf("ROM: no Kickstart header at flash 0x%08x\n",
               (unsigned)ROM_FLASH_BASE);
    } else {
        uint16_t opcode = (uint16_t)(rom_base[2] << 8 | rom_base[3]);
        uint32_t entry = (uint32_t)rom_base[4] << 24 |
                         (uint32_t)rom_base[5] << 16 |
                         (uint32_t)rom_base[6] << 8 | rom_base[7];
        printf("ROM: flash 0x%08x, header=%02x%02x opcode=%04x entry=%08lx\n",
               (unsigned)ROM_FLASH_BASE, rom_base[0], rom_base[1], opcode,
               (unsigned long)entry);
    }

    memory_map_pages();
    // frank-amiga: an A1200 gets 2 MB of Fast RAM (as a trapdoor card would
    // give it); an A500 has its slow RAM in that PSRAM instead.
    expansionFastRamSize = omegaAga ? BOARD_MAP_FAST_RAM_SIZE : 0u;
#if OMEGA_RTG
    // The card is offered to autoconfig only for KickSmash banks with
    // "rtg <n> on" (main.c, load_bank_from_sd()).
    p2Init(psram_ptr(BOARD_MAP_RTG_VRAM_OFFSET), BOARD_MAP_RTG_VRAM_SIZE,
           psram_ptr(BOARD_MAP_RTG_STATE_OFFSET));
    expansionPicasso2Vram = 0;
#endif

    printf("Memory: clearing chip RAM\n");
    memory_clear_chipram();
    printf("Memory: PSRAM clear complete\n");
}

int memory_set_rom(const uint8_t *data, uint32_t size) {
    if (!data || (size != 0x40000u && size != 0x80000u) || data[0] != 0x11) {
        return 0;
    }
    rom_base = data;
    rom_size = size;
    memory_map_pages();
    return 1;
}

void memory_clear_chipram(void) {
    // Leave longword at 0x000000 (Guru indicator) intact; clear from 4 up
    for (uint32_t b = 0; b < CHIP_REAL_BANKS; ++b)
        memset(chip_bank[b] + (b ? 0 : 4), 0, 0x10000u - (b ? 0 : 4));
    if (slow_ram_size)
        memset(slow_ram, 0, slow_ram_size);
}

// Autoconfig placed a board at base (Expansion.c), or the reset line
// unmapped it (base 0). The Fast RAM is PSRAM at BOARD_MAP_FAST_RAM_OFFSET,
// right after chip RAM, and the RTG card's VRAM follows it, so Memory.c
// reaches both through chip_ram as one window: only the bases Kickstart
// gives them, 0x200000 and 0x400000, are taken.
_Static_assert(BOARD_MAP_FAST_RAM_OFFSET ==
               BOARD_MAP_CHIPRAM_OFFSET + 0x200000u,
               "Memory.c expects Fast RAM right after chip RAM in PSRAM");
_Static_assert(BOARD_MAP_RTG_VRAM_OFFSET ==
               BOARD_MAP_CHIPRAM_OFFSET + 0x400000u,
               "Memory.c expects the VRAM at Amiga address 0x400000 in PSRAM");
static uint32_t fast_base, vram_base, regs_base;

void expansionHostMap(int board, uint32_t base) {
    switch (board) {
    case EXPANSION_FAST_RAM: fast_base = base; break;
#if OMEGA_RTG
    case EXPANSION_P2_VRAM:  vram_base = base; break;
    case EXPANSION_P2_REGS:
        regs_base = base;
        if (!base)
            p2Reset();
        return;
#endif
    default: return;
    }
    if (base && base != (board == EXPANSION_FAST_RAM ? 0x200000u : 0x400000u))
        printf("Expansion: board %d at 0x%06lx not mapped\n", board,
               (unsigned long)base);
    const int fast = fast_base == 0x200000u &&
                     expansionFastRamSize <= BOARD_MAP_FAST_RAM_SIZE;
    const int vram = fast && expansionFastRamSize == 0x200000u &&
                     vram_base == 0x400000u;
    fast_ram_size = fast ? expansionFastRamSize + (vram ? expansionPicasso2Vram : 0)
                         : 0;
    vram_from = vram ? 0x400000u : 0xFFFFFFFFu;
    memory_map_pages();
}

#if OMEGA_RTG
// VRAM pages (4 KB) the CPU or a blit changed since the display last
// copied them (rtg_display.c).
uint32_t rtg_dirty[BOARD_MAP_RTG_VRAM_SIZE >> 17];

void p2HostDirty(uint32_t offset, uint32_t length) {
    if (!length)
        return;
    // Core 1 reads VRAM uncached (rtg_display.c), so the new bytes are
    // written out of the XIP cache (write-back) first: a "clean by address"
    // per 8-byte line at the maintenance alias. Only then the pages are
    // marked, or core 1 could copy stale bytes and clear the mark.
    const uintptr_t base = PSRAM_BASE - XIP_BASE + BOARD_MAP_RTG_VRAM_OFFSET;
    for (uint32_t a = offset & ~7u; a < offset + length; a += 8u)
        *(volatile uint8_t *)(XIP_MAINTENANCE_BASE + base +
                              (a & (BOARD_MAP_RTG_VRAM_SIZE - 1)) + 3u) = 0;
    __asm volatile("dsb" ::: "memory");
    const uint32_t pages = (uint32_t)sizeof rtg_dirty * 8u;
    uint32_t first = offset >> 12, last = (offset + length - 1) >> 12;
    if (last - first >= pages)
        last = first + pages - 1;
    for (uint32_t p = first; p <= last; p++)
        rtg_dirty[(p % pages) >> 5] |= 1u << (p & 31);
}

void memory_vram_write(unsigned int address, unsigned int value, int size) {
    if (p2CpuBlt) {
        // a blit's source data, most significant byte first
        for (int i = size - 1; i >= 0; i--)
            p2BltFeed((uint8_t)(value >> (8 * i)));
        return;
    }
    for (int i = 0; i < size; i++)
        chip_ram[address + i] = (uint8_t)(value >> (8 * (size - 1 - i)));
    p2HostDirty(address - 0x400000u, (uint32_t)size);
}

static int in_regs(unsigned int address) {
    return regs_base && address - regs_base < P2_REGS_SIZE;
}
#else
// Without the RTG card: no registers to answer.
#define in_regs(address) 0
#define p2RegRead(offset) 0u
#define p2RegWrite(offset, value) ((void)0)
#endif

unsigned int memory_expansion_read(unsigned int address) {
    if (ext_rom_base && address >= 0xE00000u && address < 0xE80000u)
        return ext_rom_base[address - 0xE00000u];
    if (in_regs(address))
        return p2RegRead(address - regs_base);
    const int value = address >= EXPANSION_BASE && address < EXPANSION_END
                    ? expansionReadByte(address) : -1;
    return value < 0 ? 0 : (unsigned int)value;
}

unsigned int memory_expansion_read_word(unsigned int address) {
    if (ext_rom_base && address >= 0xE00000u && address < 0xE80000u)
        return (unsigned int)ext_rom_base[address - 0xE00000u] << 8 |
               ext_rom_base[address + 1u - 0xE00000u];
    if (in_regs(address))
        return p2RegRead(address - regs_base) << 8 |
               p2RegRead(address + 1 - regs_base);
    return memory_expansion_read(address) << 8;
}

void memory_expansion_write(unsigned int address, unsigned int value) {
    if (in_regs(address))
        p2RegWrite(address - regs_base, (uint8_t)value);
    else if (address >= EXPANSION_BASE && address < EXPANSION_END)
        expansionWriteByte(address, (uint8_t)value);
}

void memory_expansion_write_word(unsigned int address, unsigned int value) {
    if (in_regs(address)) {
        p2RegWrite(address - regs_base, (uint8_t)(value >> 8));
        p2RegWrite(address + 1 - regs_base, (uint8_t)value);
    } else {
        memory_expansion_write(address, value >> 8);
    }
}
