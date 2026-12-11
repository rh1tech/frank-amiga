// Memory interface for the RP2350 PSRAM port of Omega.
// Provides the same API as the original Memory.h so all Omega source files
// compile unchanged.  The backing store is 8 MB PSRAM instead of a 16 MB
// static array.
//
// Amiga address-to-PSRAM mapping
//   0x000000–0x1FFFFF  → PSRAM chip RAM   (2 MB)
//   0xC00000–0xD7FFFF  → custom register mirror (no slow RAM, as an A500
//                        without trapdoor RAM)
//   0xF80000–0xFFFFFF  → Flash ROM        (read-only, XIP at ROM_FLASH_BASE)
//
// Everything else returns 0 / is silently discarded on writes.

#pragma once
#include <stdint.h>

#ifdef PICO_BUILD
#include "board_config.h"
#endif

// ── chip RAM size ─────────────────────────────────────────────────────────
#define CHIPTOP 0x1FFFFFu   // 2 MB chip RAM top

// ── ROM source ────────────────────────────────────────────────────────────
// Kickstart ROM is stored in flash starting at this absolute address.
// Place the ROM file at flash offset 0x200000 (2 MB from flash start) in
// your CMakeLists.txt / UF2 combined image so it lands at 0x10200000.
#ifdef PICO_BUILD
#define ROM_FLASH_BASE  BOARD_ROM_FLASH_BASE
#define ROM_SIZE        BOARD_ROM_SIZE
#else
#define ROM_FLASH_BASE  0x10200000u
#define ROM_SIZE        0x080000u   // 512 KB max (256 KB ROMs are mirrored)
#endif

// ── Direct chip RAM access helpers (used by Chipset.c and DMA.c) ─────────
// On desktop, chip RAM is the start of the low16Meg array.
// On RP2350, it is memory-mapped PSRAM.
#ifdef PICO_BUILD
#include "psram.h"
// Byte pointer to the start of chip RAM (PSRAM-backed, memory-mapped)
#define CHIPRAM_BASE_PTR  ((uint8_t*)(BOARD_CHIPRAM_BASE + PSRAM_CHIPRAM_OFFSET))
#else
// low16Meg is declared by the desktop Memory.c
extern unsigned char low16Meg[16777216];
#define CHIPRAM_BASE_PTR  ((uint8_t*)low16Meg)
#endif

// ── Chip RAM banks (frank-amiga) ─────────────────────────────────────────
// Chip RAM is addressed through a table of 64 KB banks, so the hottest can
// live in SRAM and the rest in PSRAM (MemoryBoot.c). Every chipset DMA and
// CPU access goes through chip_ptr() / CHIPW(); addresses wrap at CHIPTOP.
#define CHIP_BANK_SHIFT 16u
#define CHIP_BANKS ((CHIPTOP + 1u) >> CHIP_BANK_SHIFT)
#define FAST_RAM_BYTES 0x200000u
#define FAST_RAM_BANKS (FAST_RAM_BYTES >> CHIP_BANK_SHIFT)
#ifdef PICO_BUILD
extern uint8_t *chip_bank[CHIP_BANKS];
extern uint8_t *fast_bank[FAST_RAM_BANKS];
extern volatile uint32_t cpu_page_heat[CHIP_BANKS + FAST_RAM_BANKS];
void cpu_heat_sample(unsigned int pc, int cycles);
extern unsigned int cpu_last_addr;   // the CPU's last RAM access (Memory.c)
#ifdef CHIP_BANK_PROFILE
extern uint32_t chip_bank_hits[CHIP_BANKS];
#endif
static inline uint8_t *chip_ptr(uint32_t a) {
    a &= CHIPTOP;
#ifdef CHIP_BANK_PROFILE
    chip_bank_hits[a >> CHIP_BANK_SHIFT]++;
#endif
    return chip_bank[a >> CHIP_BANK_SHIFT] + (a & 0xFFFFu);
}
#else
#ifdef CHIP_RANGE_CHECK
#include <stdio.h>
static inline uint8_t *chip_ptr(uint32_t a) {
    static unsigned reported;
    if (a > CHIPTOP && reported < 10) { reported++; fprintf(stderr, "CHIP OOR %08x\n", a); }
    return &low16Meg[a & CHIPTOP];
}
#else
extern uint32_t nativeChipMask;     // memory_native.c (OMEGA_A500: 512 KB)
static inline uint8_t *chip_ptr(uint32_t a) { return &low16Meg[a & nativeChipMask]; }
#endif
#endif
// Once per frame: chip RAM addresses in use and their weights; moves hot
// banks into SRAM now and then (MemoryBoot.c).
void chip_bank_sample(const uint32_t *addrs, const uint32_t *weights, int n);
extern uint32_t chip_bank_swaps, chip_bank_swap_us_max, chip_bank_swap_us_total;

// Word i of chip RAM (byte address 2i), as an lvalue, host-endian as the
// chipset code expects (it swaps bytes itself).
#define CHIPW(i) (*(uint16_t *)chip_ptr((uint32_t)(i) << 1))

// ── public API ───────────────────────────────────────────────────────────
// Called once at startup; clears chip RAM and mirrors ROM if needed.
void memory_init(void);
/* frank-amiga: the machine's RAM before memory_init(): chip RAM 512 KB,
 * 1 MB or 2 MB (smaller sizes mirror, as Agnus' address lines do) and slow
 * RAM at 0xC00000 (0, 512 KB or 1 MB). Default: an A500, 512 KB + 512 KB. */
void memory_configure(uint32_t chip_bytes, uint32_t slow_bytes);
extern uint32_t chip_ram_size, slow_ram_size;
extern uint8_t *slow_ram;
// Select a 256 KB or 512 KB Kickstart image already resident in memory.
// Returns 1 when accepted; a 256 KB image is mirrored by address decoding.
int memory_set_rom(const uint8_t *data, uint32_t size);
// frank-amiga: map a 512 KB extended ROM at 0xE00000 (NULL: none).
void memory_set_ext_rom(const uint8_t *data);
// Wipe chip RAM from address 4 upward (called on 68k RESET)
void memory_clear_chipram(void);

// Raw Amiga address read/write used by the CPU and DMA
unsigned int chipReadByte(unsigned int address);
unsigned int chipReadWord(unsigned int address);
unsigned int chipReadLong(unsigned int address);
// Instruction fetch for Musashi's prefetch (RP2350): a page-table lookup
// (chip RAM, ROM), anything else through chipReadWord/Long.
unsigned int chipFetchWord(unsigned int address);
unsigned int chipFetchLong(unsigned int address);

#ifdef PICO_BUILD
// frank-amiga: host address of each 64 KB page of RAM (chip, slow, Fast),
// NULL elsewhere (ROM: KickSmash watches its reads; registers): the CPU's
// data reads and writes go straight there (cpu_rd*/cpu_wr*, m68kconf.h).
extern uint8_t *cpu_ram_page[0x100];
unsigned int cpu_read_byte(unsigned int address);
unsigned int cpu_read_word(unsigned int address);
unsigned int cpu_read_long(unsigned int address);
void cpu_write_byte(unsigned int address, unsigned int value);
void cpu_write_word(unsigned int address, unsigned int value);
void cpu_write_long(unsigned int address, unsigned int value);
// Addresses are the CPU's 24 bits (ADDRESS_68K()).
static inline unsigned int cpu_rd8(unsigned int a) {
    const uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    return p ? p[a & 0xFFFFu] : cpu_read_byte(a);
}
static inline unsigned int cpu_rd16(unsigned int a) {
    const uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    if (p && (a & 0xFFFFu) <= 0xFFFEu) {
        uint16_t v;
        __builtin_memcpy(&v, p + (a & 0xFFFFu), 2);
        return __builtin_bswap16(v);
    }
    return cpu_read_word(a);
}
static inline unsigned int cpu_rd32(unsigned int a) {
    const uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    if (p && (a & 0xFFFFu) <= 0xFFFCu) {
        uint32_t v;
        __builtin_memcpy(&v, p + (a & 0xFFFFu), 4);
        return __builtin_bswap32(v);
    }
    return cpu_read_long(a);
}
static inline void cpu_wr8(unsigned int a, unsigned int v) {
    uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    if (p) { p[a & 0xFFFFu] = (uint8_t)v; return; }
    cpu_write_byte(a, v);
}
static inline void cpu_wr16(unsigned int a, unsigned int v) {
    uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    if (p && (a & 0xFFFFu) <= 0xFFFEu) {
        const uint16_t w = __builtin_bswap16((uint16_t)v);
        __builtin_memcpy(p + (a & 0xFFFFu), &w, 2);
        return;
    }
    cpu_write_word(a, v);
}
static inline void cpu_wr32(unsigned int a, unsigned int v) {
    uint8_t *p = cpu_ram_page[(a >> 16) & 0xFFu];
    cpu_last_addr = a;
    if (p && (a & 0xFFFFu) <= 0xFFFCu) {
        const uint32_t w = __builtin_bswap32(v);
        __builtin_memcpy(p + (a & 0xFFFFu), &w, 4);
        return;
    }
    cpu_write_long(a, v);
}

// Host address of each 64 KB page of plain memory, NULL elsewhere (see
// Memory.c). chipFetchLongInline() reads code through it without a call;
// Musashi's prefetch uses it (m68kconf.h).
extern const uint8_t *chip_fetch_page[0x100];
static inline unsigned int chipFetchLongInline(unsigned int address) {
    const uint8_t *page =
        address < 0x1000000u ? chip_fetch_page[address >> 16] : (const uint8_t *)0;
    // frank-amiga: pages need not be contiguous any more (chip RAM banks),
    // so a long straddling two takes the slow path.
    if (page && (address & 0xFFFFu) <= 0xFFFCu) {
        uint32_t v;
        __builtin_memcpy(&v, page + (address & 0xFFFFu), sizeof(v));
        return __builtin_bswap32(v);
    }
    return chipFetchLong(address);
}
#endif

#ifdef PICO_BUILD
// Autoconfig space (0xE00000-0xF7FFFF): the register byte of the board
// waiting for its address or of the RTG card, else 0; writes configure
// the boards (MemoryBoot.c, kept out of SRAM). A word reaches the card's
// even port with its high byte and the odd one with its low byte.
unsigned int memory_expansion_read(unsigned int address);
unsigned int memory_expansion_read_word(unsigned int address);
void memory_expansion_write(unsigned int address, unsigned int value);
void memory_expansion_write_word(unsigned int address, unsigned int value);
// A CPU write of `size` bytes to the RTG card's VRAM.
void memory_vram_write(unsigned int address, unsigned int value, int size);
#endif

void chipWriteByte(unsigned int address, unsigned int value);
void chipWriteWord(unsigned int address, unsigned int value);
void chipWriteLong(unsigned int address, unsigned int value);
