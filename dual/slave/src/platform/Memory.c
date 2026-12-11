// PSRAM-backed Amiga memory for the RP2350 port of Omega.
// Replaces the original Memory.c (which used a 16 MB static array).
//
// Address translation:
//   Amiga 0x000000–0x1FFFFF → PSRAM[0x000000] (chip RAM, 2 MB)
//   Amiga 0x200000–0x3FFFFF → PSRAM[0x200000] (Fast RAM, once autoconfig
//                             has placed the Zorro II board there)
//   Amiga 0x400000–0x4FFFFF → PSRAM[0x400000] (the RTG card's VRAM)
//   0xE90000–0xE9FFFF       → its registers (omega/Picasso2.c)
//   0xE80000–0xE8FFFF       → autoconfig (omega/Expansion.c, MemoryBoot.c)
//   0xC00000–0xD7FFFF       → custom register mirror (no slow RAM, as an
//                             A500 without trapdoor RAM)
//   Amiga 0xF80000–0xFFFFFF → Flash ROM at ROM_FLASH_BASE (read-only)
//   0xBFD000–0xBFFFFF       → CIA (handled via CIARead/CIAWrite)
//   0xDFF000–0xDFF1FF       → Custom chipset registers
//   0xDA0000–0xDAFFFF       → Gayle IDE (Amiga 600/1200)
//   Everything else         → open bus (reads 0, writes dropped)

#include "Memory.h"
#include "psram.h"
#include "../omega/Chipset.h"
#include "../omega/CIA.h"
#include "../omega/debug.h"
#include "../omega/DMA.h"
#include "../omega/Gayle.h"
#include "../omega/KickSmash.h"
#include "../omega/Floppy.h"
#include <string.h>
#include <stdint.h>

// ── PSRAM region base pointers (set up by MemoryBoot.c) ───────────────────
uint8_t *chip_ram;          // PSRAM + PSRAM_CHIPRAM_OFFSET
volatile uint32_t cpu_page_heat[CHIP_BANKS + FAST_RAM_BANKS];

// Where the CPU works, for the SRAM page promotion (MemoryBoot.c), sampled
// after each CPU slice (m68k_execute()): its code page and the page of its
// last data access (cpu_last_addr, Memory.h), weighted by the slice's
// cycles (a data access every ~8 cycles; code mostly hits the XIP cache).
// A frame-end sample of the address registers never won a page for the
// tables Roots' effects read; one per slice gave pages they merely point
// into SRAM over the bitplanes.
unsigned int cpu_last_addr;
static inline void cpu_heat_add(unsigned int a, uint32_t w) {
    a &= 0xFFFFFFu;
    if (a < 0x200000u)
        cpu_page_heat[(a >> CHIP_BANK_SHIFT) & (CHIP_BANKS - 1u)] += w;
    else if (a < 0x200000u + FAST_RAM_BYTES)
        cpu_page_heat[CHIP_BANKS + ((a - 0x200000u) >> CHIP_BANK_SHIFT)] += w;
}

void __not_in_flash_func(cpu_heat_sample)(unsigned int pc, int cycles) {
    if (cycles <= 0)
        return;
    cpu_heat_add(pc, (uint32_t)cycles >> 5);
    cpu_heat_add(cpu_last_addr, (uint32_t)cycles >> 3);
}

// Fast RAM, once autoconfig has placed it at 0x200000 (MemoryBoot.c): it
// follows chip RAM in PSRAM, so chip_ram[a] is its byte too. 0: none. The
// RTG card's VRAM follows at 0x400000 and is part of this window: from
// vram_from on, writes go through memory_vram_write() (a blit may take
// them as its source; the display copies what changed).
#if OMEGA_FAST_RAM
uint32_t fast_ram_size;
#define IN_FAST_RAM(a) ((a) - 0x200000u < fast_ram_size)
#else
#define IN_FAST_RAM(a) 0
#endif
// frank-amiga: slow ("trapdoor") RAM at 0xC00000 (MemoryBoot.c sizes it):
// PSRAM after the Fast RAM window. 0: none (the custom register mirror).
uint8_t *slow_ram;
uint32_t slow_ram_size;
#define IN_SLOW_RAM(a) ((a) - 0xC00000u < slow_ram_size)
#define SLOW(a) (&slow_ram[(a) - 0xC00000u])

static inline uint8_t *fast_ram_ptr(uint32_t address) {
#ifdef PICO_BUILD
    const uint32_t offset = address - 0x200000u;
    if (offset < FAST_RAM_BYTES) {
        const uint32_t page = offset >> CHIP_BANK_SHIFT;
        uint8_t *memory = fast_bank[page];
        return memory + (offset & 0xFFFFu);
    }
#endif
    return chip_ram + address;
}

#if OMEGA_RTG
uint32_t vram_from = 0xFFFFFFFFu;
#define IN_VRAM(a) __builtin_expect((a) >= vram_from, 0)
#else
#define IN_VRAM(a) 0
#endif

// ── ROM (read-only: flash via XIP, or the SD card's copy in PSRAM) ────────
const uint8_t *rom_base;
extern const uint8_t *ext_rom_base;
uint32_t       rom_size;

// ── Helpers ───────────────────────────────────────────────────────────────

// Big-endian word stored in RAM ↔ little-endian ARM read/write helpers.
// One (possibly unaligned) load or store plus REV/REV16 instead of separate
// byte accesses; Cortex-M33 permits unaligned access to XIP/PSRAM and SRAM.
static inline uint16_t ram_read_word(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return __builtin_bswap16(v);
}
static inline uint32_t ram_read_long(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return __builtin_bswap32(v);
}
static inline void ram_write_word(uint8_t *p, uint16_t v) {
    v = __builtin_bswap16(v);
    memcpy(p, &v, sizeof(v));
}
static inline void ram_write_long(uint8_t *p, uint32_t v) {
    v = __builtin_bswap32(v);
    memcpy(p, &v, sizeof(v));
}

static inline uint16_t fast_read_word(uint32_t address) {
    if (((address - 0x200000u) & 0xFFFFu) <= 0xFFFEu)
        return ram_read_word(fast_ram_ptr(address));
    return (uint16_t)(*fast_ram_ptr(address) << 8 |
                      *fast_ram_ptr(address + 1u));
}
static inline uint32_t fast_read_long(uint32_t address) {
    if (((address - 0x200000u) & 0xFFFFu) <= 0xFFFCu)
        return ram_read_long(fast_ram_ptr(address));
    return (uint32_t)fast_read_word(address) << 16 |
           fast_read_word(address + 2u);
}
static inline void fast_write_word(uint32_t address, uint16_t value) {
    if (((address - 0x200000u) & 0xFFFFu) <= 0xFFFEu) {
        ram_write_word(fast_ram_ptr(address), value);
        return;
    }
    *fast_ram_ptr(address) = (uint8_t)(value >> 8);
    *fast_ram_ptr(address + 1u) = (uint8_t)value;
}
static inline void fast_write_long(uint32_t address, uint32_t value) {
    if (((address - 0x200000u) & 0xFFFFu) <= 0xFFFCu) {
        ram_write_long(fast_ram_ptr(address), value);
        return;
    }
    fast_write_word(address, (uint16_t)(value >> 16));
    fast_write_word(address + 2u, (uint16_t)value);
}

// frank-amiga: chip RAM lives in 64 KB banks (chip_bank[], Memory.h), some
// in SRAM and the rest in PSRAM. A word or long that straddles two banks
// (an odd or 0xFFFE-0xFFFF offset) is assembled from bytes.
static inline uint16_t chip_read_word(uint32_t a) {
    if ((a & 0xFFFFu) <= 0xFFFEu) return ram_read_word(chip_ptr(a));
    return (uint16_t)(*chip_ptr(a) << 8 | *chip_ptr(a + 1u));
}
static inline uint32_t chip_read_long(uint32_t a) {
    if ((a & 0xFFFFu) <= 0xFFFCu) return ram_read_long(chip_ptr(a));
    return (uint32_t)chip_read_word(a) << 16 | chip_read_word(a + 2u);
}
static inline void chip_write_word(uint32_t a, uint16_t v) {
    if ((a & 0xFFFFu) <= 0xFFFEu) { ram_write_word(chip_ptr(a), v); return; }
    *chip_ptr(a) = (uint8_t)(v >> 8);
    *chip_ptr(a + 1u) = (uint8_t)v;
}
static inline void chip_write_long(uint32_t a, uint32_t v) {
    if ((a & 0xFFFFu) <= 0xFFFCu) { ram_write_long(chip_ptr(a), v); return; }
    chip_write_word(a, (uint16_t)(v >> 16));
    chip_write_word(a + 2u, (uint16_t)v);
}

// ── ROM helper: 256 KB ROM mirrored to fill 512 KB slot ──────────────────
static inline uint32_t rom_addr(uint32_t amiga_addr) {
    uint32_t offset = amiga_addr - 0xF80000u;
    // If only a 256 KB ROM (0x40000), mirror it twice
    if (rom_size <= 0x40000u) offset &= 0x3FFFFu;
    return offset;
}
static inline const uint8_t *rom_ptr(uint32_t amiga_addr) {
    return rom_base + rom_addr(amiga_addr);
}

// ── Page table for instruction fetches (filled by MemoryBoot.c) ──────────
// One entry per 64 KB page of the 24-bit 68000 address space: the host
// address of the page's first byte where the page is plain memory (chip
// RAM, ROM with its 256 KB mirror), NULL elsewhere (registers, CIAs, Gayle,
// unmapped). An instruction fetch then costs one lookup wherever the code
// runs. Data accesses keep their range checks: a lookup in front of them
// slowed register accesses (idle screens -1 %) without helping.
#define PAGE_SHIFT 16
#define PAGE_COUNT (0x1000000u >> PAGE_SHIFT)
const uint8_t *chip_fetch_page[PAGE_COUNT];
uint8_t *cpu_ram_page[PAGE_COUNT];

// Host pointer for a 68000 address in plain memory, or NULL.
static inline const uint8_t *fetch_ptr(uint32_t address) {
    if (address >= 0x1000000u)
        return NULL;
    const uint8_t *page = chip_fetch_page[address >> PAGE_SHIFT];
    return page ? page + (address & ((1u << PAGE_SHIFT) - 1)) : NULL;
}

// ── 0xC00000–0xD7FFFF: custom register mirror ───────────────────────────
// Past the slow RAM (frank-amiga: IN_SLOW_RAM() is decoded first), as on an
// A500 without it, the custom chips answer in this range with their
// registers repeated every 512 bytes; Kickstart's memory sizing tells the
// mirror from RAM by writing INTENA through it and reading INTENAR.
#define MIRROR_START 0xC00000u
#define MIRROR_END   0xD80000u
static inline int in_custom_mirror(uint32_t address) {
    return address >= MIRROR_START && address < MIRROR_END;
}
static inline uint32_t custom_mirror(uint32_t address) {
    return 0xDFF000u | (address & 0x1FFu);
}


// ── Beam position reads (VPOSR, VHPOSR) ──────────────────────────────────
// With the chipset on the other core, the CPU works the beam out from its
// own time (parBeamRead()) instead of waiting for the chipset at each read
// of a beam-polling loop.
#ifdef FRANK_BEAM_CHECK
volatile uint32_t beam_fast, beam_bad, beam_bad_last;
#endif
static inline int beam_read(uint32_t *vp, uint32_t *vh) {
#ifdef FRANK_PARALLEL
    if (!parBeamRead(vp, vh))
        return 0;
#ifdef FRANK_BEAM_CHECK
    parSync();
    beam_fast++;
    if (*vp != chipset.vposr || *vh != chipset.vhposr) {
        beam_bad++;
        beam_bad_last = *vh << 16 | chipset.vhposr;
    }
#endif
    return 1;
#else
    (void)vp; (void)vh;
    return 0;
#endif
}

// ── chipReadByte ──────────────────────────────────────────────────────────
unsigned int chipReadByte(unsigned int address) {
    // Chip RAM is by far the most common target; test it first.
    if (address <= CHIPTOP) return *chip_ptr(address);
    if (IN_FAST_RAM(address)) return *fast_ram_ptr(address);
    if (IN_SLOW_RAM(address)) return *SLOW(address);
    // ROM
    if (address >= 0xF80000u) {
        if (!rom_base) return 0;
        return rom_ptr(address)[0];
    }
    // Autoconfig / Z2 space above chipset
    if (address > 0xDFFFFFu) return memory_expansion_read(address);
    // Custom chipset registers
    if (address > 0xDFEFFFu) {
        uint32_t off = address & 0x1FFu;
        if (off - 4u < 4u) {
            uint32_t vp, vh;
            if (beam_read(&vp, &vh)) {
                const uint32_t w = off < 6u ? vp : vh;
                return (off & 1u) ? (w & 0xFFu) : (w >> 8);
            }
        }
        DMA_CATCH_UP_REG(0, off >> 1);
        debugChipAddress = off;
        if (off >= 32u) return 0;
        {
            const unsigned int v = getChipReg8[off]();
            DMA_SPIN(off >> 1, v);
            return v;
        }
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) return readGayleB(address);
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu)
        return in_custom_mirror(address) ? chipReadByte(custom_mirror(address)) : 0;
    // CIA A
#ifdef FRANK_PARALLEL
    // frank-amiga: CIA A's PRA (mouse buttons, joystick fire, the selected
    // drive's status) without waiting for the chipset: what floppyState()
    // would make it, written nowhere, at most PAR_LEAD_SLOTS old as for
    // INTREQR. Main loops poll the left button (Roots: ~480 reads a frame,
    // each a handoff between the cores).
    if (address == 0xBFE001u && parSkipSync(0, PAR_REG_CIAA_PRA)) {
        const unsigned int v = (CIAA.pra & 0xC3u) | df[driveSelected].pra;
        DMA_SPIN(PAR_REG_CIAA_PRA, v);
        return v;
    }
#endif
    if (address >= 0xBFD000u && address < 0xC00000u) DMA_CATCH_UP();
    if (address >= 0xBFE001u) return CIARead(&CIAA, (address - 0xBFE001u) >> 8);
    // CIA B
    if (address >= 0xBFD000u) return CIARead(&CIAB, (address - 0xBFD000u) >> 8);
    // Chip RAM (2 MB, address wraps)
    address &= CHIPTOP;
    return *chip_ptr(address);
}

// ── chipReadWord ─────────────────────────────────────────────────────────
unsigned int chipReadWord(unsigned int address) {
    if (address <= CHIPTOP) return chip_read_word(address);
    if (IN_FAST_RAM(address)) return fast_read_word(address);
    if (IN_SLOW_RAM(address)) return ram_read_word(SLOW(address));
    // ROM
    if (address > 0xF7FFFFu) {
        if (!rom_base) return 0;
        return ram_read_word(rom_ptr(address));
    }
    // Autoconfig space
    if (address > 0xDFFFFFu) return memory_expansion_read_word(address);
    // Custom chipset registers
    if (address > 0xDFEFFFu) {
        uint32_t off = (address & 0x1FFu) >> 1;
        if (off - 2u < 2u) {
            uint32_t vp, vh;
            if (beam_read(&vp, &vh))
                return off == 2u ? vp : vh;
        }
        DMA_CATCH_UP_REG(0, off);
        // Only a handful of registers are readable; DeniseID is the fallback
        if (off > 16) {
            if (off == 62) return chipset.deniseid;
            debugChipAddress = off;
            return chipset.deniseid;
        }
        debugChipAddress = off;
        {
            const unsigned int v = getChipReg16[off]();
            DMA_SPIN(off, v);
            return v;
        }
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) return readGayle(address);
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu)
        return in_custom_mirror(address) ? chipReadWord(custom_mirror(address)) : 0;
    // CIA A/B: each chip on its half of the bus
    if (address >= 0xBFD000u) { DMA_CATCH_UP(); return CIAReadWord(address); }
    // 24-bit expansion fast RAM (not present → open bus)
    if (address > 0x1FFFFFu) return 0;
    // Chip RAM
    address &= CHIPTOP;
    return chip_read_word(address);
}

// ── chipReadLong ─────────────────────────────────────────────────────────
unsigned int chipReadLong(unsigned int address) {
    if (address <= CHIPTOP) return chip_read_long(address);
    if (IN_FAST_RAM(address)) return fast_read_long(address);
    if (IN_SLOW_RAM(address)) return ram_read_long(SLOW(address));
    // ROM (and the KickSmash ROM switcher's messages: omega/KickSmash.c)
    if (address > 0xF7FFFFu) {
        if (__builtin_expect(kickSmashWatches(address), 0)) {
            uint32_t value;
            if (kickSmashReadLong(address, &value)) return value;
        }
        if (!rom_base) return 0;
        return ram_read_long(rom_ptr(address));
    }
    // frank-amiga: the extended ROM (MemoryBoot.c), before the custom
    // registers' range swallows it.
    if (address >= 0xE00000u && address < 0xE80000u && ext_rom_base)
        return ram_read_long(&ext_rom_base[address - 0xE00000u]);
    // Custom chipset registers (32-bit = two 16-bit reads)
    if (address > 0xDFEFFFu) {
        if ((address & 0x1FFu) == 4u) {
            uint32_t vp, vh;
            if (beam_read(&vp, &vh))
                return vp << 16 | vh;
        }
        DMA_CATCH_UP();
        uint32_t off = (address & 0x1FFu) >> 1;
        // getChipReg32 covers only the first 16 registers; everything else
        // (including autoconfig space) reads 0 like its noReadL entries.
        if (off >= 16u) return 0;
        debugChipAddress = off;
        return getChipReg32[off]();
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) return readGayleL(address);
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu)
        return in_custom_mirror(address) ? chipReadLong(custom_mirror(address)) : 0;
    // CIA A/B: two word accesses
    if (address >= 0xBFD000u) {
        DMA_CATCH_UP();
        return (uint32_t)CIAReadWord(address) << 16 | CIAReadWord(address + 2u);
    }
    // 24-bit fast RAM
    if (address > 0x1FFFFFu) return 0;
    // Chip RAM
    address &= CHIPTOP;
    return chip_read_long(address);
}

// ── chipWriteByte ─────────────────────────────────────────────────────────
void chipWriteByte(unsigned int address, unsigned int value) {
    if (address <= CHIPTOP) { *chip_ptr(address) = (uint8_t)value; return; }
    if (IN_SLOW_RAM(address)) { *SLOW(address) = (uint8_t)value; return; }
    if (IN_FAST_RAM(address)) {
        if (IN_VRAM(address))
            memory_vram_write(address, value, 1);
        else
            *fast_ram_ptr(address) = (uint8_t)value;
        return;
    }
    if (address >= 0xF80000u) return;  // ROM: no-op
    if (address > 0xDFFFFFu) {         // autoconfig
        memory_expansion_write(address, value);
        return;
    }
    // Custom chipset: the 68000 drives a byte on both halves of the data
    // bus and the custom chips latch the whole word, so a byte write sets
    // the register to the byte twice (DiagROM's raster test writes COLOR00's
    // low byte: 0x47 -> 0x4747, colour 0x747).
    if (address > 0xDFEFFFu) {
        DMA_CATCH_UP();
        chipWriteWord(address & ~1u, (value & 0xFFu) * 0x0101u);
        return;
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) { writeGayleB(address, value); return; }
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu) {
        if (in_custom_mirror(address))
            chipWriteByte(custom_mirror(address), value);
        return;
    }
    // CIA A
    if (address >= 0xBFA001u && address < 0xC00000u) DMA_CATCH_UP();
    if (address >= 0xBFE001u) { CIAWrite(&CIAA, (address - 0xBFE001u) >> 8, (uint8_t)value); return; }
    // CIA B
    if (address >= 0xBFD000u) { CIAWrite(&CIAB, (address - 0xBFD000u) >> 8, (uint8_t)value); return; }
    // Alternative CIA A mirror seen in KS3
    if (address >= 0xBFA001u) { CIAWrite(&CIAA, (address - 0xBFA001u) >> 8, (uint8_t)value); return; }
    // Chip RAM
    if (address > 0x1FFFFFu) return;
    address &= CHIPTOP;
    *chip_ptr(address) = (uint8_t)value;
}

// ── chipWriteWord ─────────────────────────────────────────────────────────
void chipWriteWord(unsigned int address, unsigned int value) {
    if (address <= CHIPTOP) {
        chip_write_word(address, (uint16_t)value);
        return;
    }
    if (IN_SLOW_RAM(address)) { ram_write_word(SLOW(address), (uint16_t)value); return; }
    if (IN_FAST_RAM(address)) {
        if (IN_VRAM(address))
            memory_vram_write(address, value, 2);
        else
            fast_write_word(address, (uint16_t)value);
        return;
    }
    if (address >= 0xF80000u) return;
    if (address > 0xDFFFFFu) {         // autoconfig, the RTG card's registers
        memory_expansion_write_word(address, value);
        return;
    }
    // Custom chipset registers
    if (address > 0xDFEFFFu) {
        uint32_t off = (address & 0x1FFu) >> 1;
        if (DMA_COLOUR_DEFER(off, value))
            return;
        DMA_CATCH_UP_REG(1, off);
        // The registers repeat every 0x200 (only A1-A8 select one).
        debugChipAddress = off;
        debugChipValue   = value;
        dmaIdleCacheValid = 0;
        putChipReg16[off]((uint16_t)value);
        return;
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) { writeGayle(address, value); return; }
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu) {
        if (in_custom_mirror(address))
            chipWriteWord(custom_mirror(address), value);
        return;
    }
    // CIA: each chip takes its half of the word
    if (address >= 0xBFD000u) { DMA_CATCH_UP(); CIAWriteWord(address, (uint16_t)value); return; }
    // Chip RAM
    if (address > 0x1FFFFFu) return;
    address &= CHIPTOP;
    chip_write_word(address, (uint16_t)value);
}

// ── chipWriteLong ─────────────────────────────────────────────────────────
void chipWriteLong(unsigned int address, unsigned int value) {
    if (address <= CHIPTOP) {
        chip_write_long(address, value);
        return;
    }
    if (IN_SLOW_RAM(address)) { ram_write_long(SLOW(address), value); return; }
    if (IN_FAST_RAM(address)) {
        if (IN_VRAM(address))
            memory_vram_write(address, value, 4);
        else
            fast_write_long(address, value);
        return;
    }
    if (address >= 0xF80000u) return;
    // Custom chipset registers
    if (address > 0xDFEFFFu) {
        uint32_t off = (address & 0x1FFu) >> 1;
        // Two colour registers: both deferred (the second may only fail if
        // the first did not, the queue being full: then both sync).
        if (off - 0xC0u < 31u && DMA_COLOUR_DEFER(off, value >> 16)) {
            if (!DMA_COLOUR_DEFER(off + 1u, value & 0xFFFFu)) {
                DMA_CATCH_UP_REG(1, off + 1u);
                putChipReg16[off + 1u]((uint16_t)value);
            }
            return;
        }
        // Two registers: both must allow it (a long write to BLTDPTL also
        // writes BLTSIZE).
        DMA_CATCH_UP_REG(1, off | ((off + 1u) << 8));
        debugChipAddress = off;
        dmaIdleCacheValid = 0;
        putChipReg32[off](value);
        return;
    }
    // Gayle/IDE
    if (address > 0xD9FFFFu) { writeGayleL(address, value); return; }
    // Custom register mirror (no slow RAM)
    if (address > 0xBFFFFFu) {
        if (in_custom_mirror(address))
            chipWriteLong(custom_mirror(address), value);
        return;
    }
    // CIA: two word writes
    if (address >= 0xBFD000u) {
        DMA_CATCH_UP();
        CIAWriteWord(address, (uint16_t)(value >> 16));
        CIAWriteWord(address + 2u, (uint16_t)value);
        return;
    }
    // 24-bit fast RAM area (not present)
    if (address > 0x1FFFFFu) return;
    // Chip RAM
    address &= CHIPTOP;
    chip_write_long(address, value);
}

// ── Instruction fetch (Musashi prefetch) ─────────────────────────────────
// Code runs from ROM, chip or Fast RAM: one page-table lookup; anything
// else takes the general data path.
unsigned int chipFetchLong(unsigned int address) {
    const uint8_t *p = fetch_ptr(address);
    if (p)
        return ram_read_long(p);
    return chipReadLong(address);
}

unsigned int chipFetchWord(unsigned int address) {
    const uint8_t *p = fetch_ptr(address);
    if (p)
        return ram_read_word(p);
    return chipReadWord(address);
}
