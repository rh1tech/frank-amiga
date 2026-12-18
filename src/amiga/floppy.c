// Floppy drives and disk DMA.
//
// ADF images are MFM-encoded one track at a time into a 6334-word buffer (the
// platform's, amiga_config_t.track), the length of a real DD track at 300 rpm /
// 500 kbit/s: 11 sectors of 544 words
// (AAAA AAAA 4489 4489, info, label, two checksums, 512 data bytes split into
// odd/even halves) followed by a gap.  A read DMA copies DSKLEN words out of
// that ring starting at the current rotational position (after the next sync
// word when ADKCON WORDSYNC is set), exactly as the head would see them, so
// trackdisk.device's normal "read a whole revolution and find the sectors"
// logic works unchanged.  Write DMA decodes the MFM back into sectors.
//
// A read's words reach chip RAM as the disk turns, `turbo` times as fast as on
// hardware (amiga_set_floppy_speed; FLOPPY_TURBO by default, 1 = real speed,
// 32 us per word): 2 * turbo a line, DSKBLK when the last is in.  While a DMA
// runs the index pulses come `turbo` times as often too: a drive that spins
// faster, so a transfer still spans as many revolutions as on hardware.  (They
// all moved at the DMA's start once: Super Cars' loader reads the sectors up to
// the gap one word more than it needs, decodes the last as soon as that word
// is in and starts the read for the rest at once - with every word there at
// the start, that came before the read had run, the head went back to where it
// really was, and the rest began at sector 10 instead of sector 0.)  Barbarian
// (Palace) starts a two-revolution read on an index pulse and stops it on the
// third, its DSKBLK handler only a fallback; with the index at real speed the
// read ended first, the loader returned with its index handler still on the
// level 6 vector and the next pulse, in the OS's context, never cleared EXTER.
//
// A disk put into a drive that holds one (or was emptied less than SWAP_LINES
// ago) goes in only after the drive has been empty for SWAP_LINES: Kickstart
// polls /CHNG now and then, and a swap from the menu (no emulated time between
// eject and insert) was not noticed - Dune II waited for disk 5 forever with
// it in DF0. KS 1.3 needs about half a second; two are given.
//
// DF0..DF(n-1) are connected (floppy_set_drives; none on the CD32: every line
// high, a disk left in a drive is not read). Kickstart finds the external
// ones by their ID, shifted out on /RDY while the motor is off: a 3.5" DD drive
// answers all ones (/RDY low), an empty port all zeros (every line high).
//
// The drive's noise (amiga_set_drive_sound, floppy_sound): made here, no
// recordings - each /STEP pulse to a connected drive strikes two resonators (a
// ~2.4 kHz tick of 1.5 ms and a ~380 Hz thump of 6 ms; a seek's steps 3 ms apart
// become the familiar buzz, Kickstart's probing of an empty drive the click
// every few seconds), and a spinning motor is noise low-passed at ~250 Hz.
// The hard disk is heard through it too: the heads' move to
// another cylinder strikes a ~1.3 kHz resonator of 2.5 ms, harder the further
// they go, 4 ms apart at the least (floppy_sound_hd, ide.c: a file's scattered blocks are the chatter, a
// long read a soft tick per cylinder).  The CD is silent.
#include <string.h>
#include "amiga_int.h"

#ifndef FLOPPY_TURBO
#define FLOPPY_TURBO 4
#endif
static uint32_t turbo = FLOPPY_TURBO;   // amiga_set_floppy_speed

void amiga_set_floppy_speed(int mult) {
    turbo = mult <= 1 ? 1 : mult <= 2 ? 2 : mult <= 4 ? 4 : 8;
}

#define NDRIVES       4
#define SECTORS       11
#define SECTOR_WORDS  544
#define TRACK_WORDS   AMIGA_TRACK_WORDS
#define CYLINDERS     80
#define SWAP_LINES    (2 * 50 * AMIGA_LINES_LONG)   // a swapped disk stays out 2 s

typedef struct {
    amiga_disk_t disk;
    bool     inserted;
    bool     motor;
    bool     changed;       // /CHNG latched low until a step with a disk in
    uint8_t  cyl;
    bool     pending;       // `next` goes in once the drive was empty SWAP_LINES
    amiga_disk_t next;
    uint32_t empty_lines;   // lines since the drive became empty (saturating)
} drive_t;

static drive_t  drv[NDRIVES];
static int      ndrives = 1;             // connected drives, DF0 first
static uint8_t  prb_last = 0xFF;
static int      side;                    // 0 = lower head
static int      sel = -1;                // lowest selected drive or -1

static int      trk_drive = -1, trk_num = -1;
// frank-amiga: the words of the track in the buffer - TRACK_WORDS for an ADF's,
// what a flux image's track holds for an IPF's or an SCP's (amiga_disk_t.mfm).
static uint32_t trk_words = TRACK_WORDS;
static uint32_t rot_pos;                 // word under the head
// frank-amiga: a timed track (amiga_disk_t.cells: the bit cells vary along it,
// as Copylock's do) turns at its real speed, whatever `turbo` says - the
// two-chip build's model (dual/omega/Floppy.c floppyWordDue): a line gives
// 64 us of credit, a word takes 16 of its cells, the head (and a read's
// words) move on as the credit allows.  The table is the flux layer's, for
// the track in the buffer (t_n 0: a uniform track).
static const uint16_t *t_cells;
static int      t_n;
static int32_t  t_credit;                // ns the disk has turned and no word took yet
static bool     rd_seek;                 // a timed read waits for its sync word to come round
static uint32_t rd_win;                  // the bits gone by meanwhile (Paula's shift register)
#define T_LINE_NS 64000

static uint32_t dskpt;
static uint16_t dsklen, dsklen_prev, dsksync = 0x4489;
static bool     dma_on, dma_write;
static int      dma_drive;
static uint32_t dma_lines_left;
// The read running: where its data started on the track, how many words, and
// its time in lines - to put the head where it is when the read is cut short.
static uint32_t rd_pos0, rd_words, rd_lines;
static bool     rd_active;
static uint32_t rd_copied;               // its words in chip RAM so far (rd_copy)
static uint32_t dma_end_frame;           // A.frame when the last DMA ended (amiga_floppy_status)
static int      last_drive = -1;
static uint8_t  last_sector = 11;        // where the last DMA started (amiga_floppy_status)
static uint32_t index_lines;
static bool     snd_step;                // a /STEP pulse not yet heard (floppy_sound)
static uint16_t snd_hd;                  // the hard disk's heads moved: the strike not yet heard

// ---- MFM --------------------------------------------------------------------
// Data bits sit in the 0x5555 positions; a clock bit is 1 between two zeros.
static int mfm_prev;   // last data bit emitted
static int wpos;

static void put_raw(uint16_t w) {
    A.cfg.track[wpos++] = w;
    mfm_prev = w & 1;
}

static void put_data16(uint16_t d) {
    uint16_t w = d & 0x5555;
    uint16_t clk = (uint16_t)(~((w << 1) | (w >> 1) | (mfm_prev << 15)) & 0xAAAA);
    A.cfg.track[wpos++] = w | clk;
    mfm_prev = w & 1;
}

static void put_data32(uint32_t d) {
    put_data16((uint16_t)(d >> 16));
    put_data16((uint16_t)d);
}

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// The track's 11 sectors come from the image in one read, into the end of the
// track buffer, and are encoded from there towards it: sector by sector (11
// single-block reads from an SD card) a track took most of a frame's spare
// time, the frames after it started late and were skipped (dsk 2 ms a frame in
// the PERF line while a game loaded).  A sector is copied out before it is
// encoded, and the words of the sectors before it end below the next one's
// bytes (the assert).  A read that fails is tried again sector by sector.
#define TRACK_BYTES (SECTORS * 512)
_Static_assert((SECTORS - 1) * (SECTOR_WORDS * 2 - 512) <= TRACK_WORDS * 2 - TRACK_BYTES,
               "encode_track: the MFM words would run over the sectors not yet encoded");

static void encode_track(int d, int tnum) {
    if (drv[d].disk.mfm) {                                       // frank-amiga: a flux image
        uint32_t n = drv[d].disk.mfm(drv[d].disk.ctx, tnum, A.cfg.track, AMIGA_TRACK_MAX_WORDS);
        if (n < 512) {                                           // unformatted: noise without a sync
            for (n = 0; n < TRACK_WORDS; n++) A.cfg.track[n] = (uint16_t)(0x9254u ^ (n * 0x2D5Bu));
        }
        trk_words = n;
        trk_drive = d; trk_num = tnum;
        t_n = 0;
        if (drv[d].disk.cells && n >= 512) t_cells = drv[d].disk.cells(drv[d].disk.ctx, &t_n);
        if (!t_cells) t_n = 0;
        t_credit = 0;
        return;
    }
    trk_words = TRACK_WORDS;
    t_n = 0;
    uint8_t sec[512];
    const uint8_t *raw = (const uint8_t *)A.cfg.track + TRACK_WORDS * 2 - TRACK_BYTES;
    const uint32_t toff = (uint32_t)tnum * TRACK_BYTES;
    const bool whole = drv[d].disk.read && toff + TRACK_BYTES <= drv[d].disk.size &&
                       !drv[d].disk.read(drv[d].disk.ctx, toff, (void *)raw, TRACK_BYTES);
    wpos = 0; mfm_prev = 0;
    for (int s = 0; s < SECTORS; s++) {
        uint32_t off = toff + (uint32_t)s * 512u;
        if (whole) memcpy(sec, raw + s * 512, sizeof sec);
        else if (!drv[d].disk.read || off + 512 > drv[d].disk.size ||
                 drv[d].disk.read(drv[d].disk.ctx, off, sec, 512))
            memset(sec, 0, sizeof sec);

        put_data16(0); put_data16(0);         // AAAA AAAA
        put_raw(0x4489); put_raw(0x4489);
        uint32_t info = 0xFF000000u | ((uint32_t)tnum << 16) | ((uint32_t)s << 8) | (uint32_t)(SECTORS - s);
        uint32_t io = (info >> 1) & 0x55555555u, ie = info & 0x55555555u;
        put_data32(io); put_data32(ie);
        for (int i = 0; i < 8; i++) put_data32(0);                 // label (16 bytes, odd + even)
        uint32_t hsum = io ^ ie;
        put_data32((hsum >> 1) & 0x55555555u); put_data32(hsum & 0x55555555u);
        uint32_t dsum = 0;
        for (int i = 0; i < 128; i++) {
            uint32_t v = rd32(sec + i * 4);
            dsum ^= ((v >> 1) & 0x55555555u) ^ (v & 0x55555555u);
        }
        dsum &= 0x55555555u;
        put_data32((dsum >> 1) & 0x55555555u); put_data32(dsum & 0x55555555u);
        for (int i = 0; i < 128; i++) put_data32((rd32(sec + i * 4) >> 1) & 0x55555555u);
        for (int i = 0; i < 128; i++) put_data32(rd32(sec + i * 4) & 0x55555555u);
    }
    while (wpos < TRACK_WORDS) put_data16(0);                      // gap
    trk_drive = d; trk_num = tnum;
}

static void ensure_track(int d) {
    int tnum = drv[d].cyl * 2 + side;
    if (trk_drive != d || trk_num != tnum) encode_track(d, tnum);
}

// The track under drive d's head is in the buffer and timed.
static inline bool timed(int d) {
    return t_n && d >= 0 && trk_drive == d && trk_num == drv[d].cyl * 2 + side;
}
// ns a word at bit `bit` of the track takes (16 of its block's cells).
static inline int32_t t_word_ns(uint32_t bit) {
    uint32_t b = (bit % (trk_words * 16u)) >> 8;
    if (b >= (uint32_t)t_n) b = (uint32_t)t_n - 1u;
    return 16 * (int32_t)t_cells[b];
}

// Decode a write-DMA buffer (chip RAM words) back into sectors.
static uint32_t chip32(uint32_t a) {
    return ((uint32_t)chip_rw(a) << 16) | chip_rw(a + 2);
}

static void decode_write(int d, uint32_t ptr, uint32_t words) {
    if (!drv[d].disk.write) return;
    uint32_t end = ptr + words * 2;
    for (uint32_t a = ptr; a + SECTOR_WORDS * 2 <= end + 4; a += 2) {
        if (chip_rw(a) != 0x4489) continue;
        while (chip_rw(a) == 0x4489 && a < end) a += 2;
        uint32_t info = ((chip32(a) & 0x55555555u) << 1) | (chip32(a + 4) & 0x55555555u);
        int tnum = (info >> 16) & 0xFF, s = (info >> 8) & 0xFF;
        if ((info >> 24) != 0xFF || s >= SECTORS || tnum >= CYLINDERS * 2) continue;
        uint32_t data = a + 8 + 32 + 8 + 8;
        if (data + 1024 > end) break;
        uint8_t sec[512];
        for (int i = 0; i < 128; i++) {
            uint32_t v = ((chip32(data + i * 4) & 0x55555555u) << 1) |
                         (chip32(data + 512 + i * 4) & 0x55555555u);
            sec[i * 4] = (uint8_t)(v >> 24); sec[i * 4 + 1] = (uint8_t)(v >> 16);
            sec[i * 4 + 2] = (uint8_t)(v >> 8); sec[i * 4 + 3] = (uint8_t)v;
        }
        drv[d].disk.write(drv[d].disk.ctx, ((uint32_t)tnum * SECTORS + (uint32_t)s) * 512u, sec, 512);
        a = data + 1024 - 2;
    }
    trk_drive = -1;   // re-encode from the image next time
}

static void put_in(int d, const amiga_disk_t *disk);

// ---- DMA ----------------------------------------------------------------------
static void dma_start_(void);
static void dma_start(void) {
    const int prof = prof_switch(AMIGA_PROF_DISK);
    dma_start_();
    prof_switch(prof);
}

// frank-amiga: a flux image's track is a stream of bits, its sectors at any bit
// offset (an ADF's, encoded here, are all word-aligned): Paula's sync matches at
// every bit, as the shift register does - the DMA starts after the first sync
// word found and, while it runs, a sync word anywhere realigns the words on it
// (the word cut short is dropped, the sync word goes to memory whole).
static inline uint16_t bits16(const uint16_t *t, uint32_t tw, uint32_t bit) {
    const uint32_t w = (bit >> 4) % tw, o = bit & 15;
    const uint32_t v = (uint32_t)t[w] << 16 | t[w + 1 < tw ? w + 1 : 0];
    return (uint16_t)(v >> (16 - o));
}

// The running read's words up to `upto` into chip RAM, the head after them.
// rd_bit is where the next word starts (a flux track's may be at any bit).
static uint32_t rd_bit;
static bool     rd_sync;                 // WORDSYNC was on at its start (flux realigns)
static void rd_copy(uint32_t upto) {
    if (upto > rd_words) upto = rd_words;
    if (upto > rd_copied && drv[dma_drive].inserted) {
        ensure_track(dma_drive);        // the same track, unless it stepped (or a snapshot load)
        const uint16_t *track = A.cfg.track;
        const uint32_t tw = trk_words, tbits = tw * 16u;
        uint32_t bit = rd_bit % tbits;
        if (drv[dma_drive].disk.mfm) {
            for (uint32_t n = rd_copied; n < upto; n++) {
                uint16_t w = bits16(track, tw, bit);
                if (rd_sync && w != dsksync) {
                    // a sync word starting inside this word: realign on it
                    for (uint32_t k = 1; k < 16; k++)
                        if (bits16(track, tw, bit + k) == dsksync) { bit += k; w = dsksync; break; }
                }
                chip_ww(dskpt + n * 2, w);
                bit += 16;
                if (bit >= tbits) bit -= tbits;
            }
        } else {
            uint32_t pos = bit / 16u;
            for (uint32_t n = rd_copied; n < upto; n++) {
                chip_ww(dskpt + n * 2, track[pos]);
                if (++pos == tw) pos = 0;
            }
            bit = pos * 16u;
        }
        rd_bit = bit;
        rd_copied = upto;
    }
    rot_pos = rd_bit / 16u % trk_words;
}

// A read stopped before its end (DSKLEN written again): the words in so far
// stay, the head is after them - as far as the time it ran.  RoboCop's loader
// reads one sector, looks at its header as soon as it is in, and restarts at
// once for a sector it does not want - with the head at the read's end it
// found every other sector only, and waited forever for the odd ones.
static void abort_read(void) {
    if (!rd_active) return;
    rd_copy(timed(dma_drive) ? rd_copied : (rd_lines - dma_lines_left) * 2 * turbo);
    rd_active = false;
}

// frank-amiga: a flux image's read starts after a sync word at any bit.
static void dma_read_bits(uint32_t words) {
    const uint16_t *track = A.cfg.track;
    const uint32_t tw = trk_words, tbits = tw * 16u;
    uint32_t bit = (rot_pos % tw) * 16u;
    rd_sync = (A.adkcon & 0x0400) != 0;
    if (rd_sync && timed(sel)) {
        // A timed track: the sync word comes round as the disk turns
        // (floppy_line) - Copylock times a read from its start to DSKBLK.
        last_sector = (uint8_t)(bit / 16u / SECTOR_WORDS);
        rd_pos0 = bit / 16u; rd_words = words; rd_lines = dma_lines_left; rd_active = true;
        rd_bit = bit; rd_copied = 0;
        rd_seek = true; rd_win = 0;
        return;
    }
    rd_seek = false;
    if (rd_sync) {                         // WORDSYNC: start after the next sync word, at any bit
        uint32_t i;
        for (i = 0; i < tbits; i++)
            if (bits16(track, tw, bit + i) == dsksync) break;
        if (i == tbits) return;            // no sync on this track: hang like a real drive
        bit = (bit + i + 16) % tbits;
        amiga_set_intreq(INTF_DSKSYNC);
    }
    last_sector = (uint8_t)(bit / 16u / SECTOR_WORDS);
    rd_pos0 = bit / 16u; rd_words = words; rd_lines = dma_lines_left; rd_active = true;
    rd_bit = bit; rd_copied = 0;
    rot_pos = bit / 16u;                // the words follow line by line (floppy_line)
}

static void dma_start_(void) {
    uint32_t words = dsklen & 0x3FFF;
    if (dma_on) abort_read();
    dma_drive = sel;
    if (sel >= 0) last_drive = sel;
    dma_write = (dsklen & 0x4000) != 0;
    dma_on = true;
    dma_lines_left = words / (2 * turbo) + 1;
    if (sel < 0 || sel >= ndrives || !drv[sel].inserted || !drv[sel].motor) {
        return;   // nothing spinning: the transfer never completes, as on hardware
    }
    last_sector = (uint8_t)(rot_pos % trk_words / SECTOR_WORDS);
    if (dma_write) return;              // data decoded at completion
    ensure_track(sel);
    if (timed(sel)) dma_lines_left = 0xFFFFFFu;   // a timed track: done when its words are (floppy_line)
    if (drv[sel].disk.mfm) { dma_read_bits(words); return; }   // frank-amiga: a flux image
    const uint16_t *track = A.cfg.track;
    const uint32_t tw = trk_words;
    uint32_t pos = rot_pos % tw;
    if (A.adkcon & 0x0400) {            // WORDSYNC: start after the next sync word
        uint32_t i;
        for (i = 0; i < tw; i++)
            if (track[(pos + i) % tw] == dsksync) break;
        if (i == tw) { return; }        // no sync on this track: hang like a real drive
        pos = (pos + i + 1) % tw;
        amiga_set_intreq(INTF_DSKSYNC);
    }
    last_sector = (uint8_t)(pos / SECTOR_WORDS);
    rd_pos0 = pos; rd_words = words; rd_lines = dma_lines_left; rd_active = true;
    rd_bit = pos * 16u; rd_sync = false; rd_copied = 0; rd_seek = false;
    rot_pos = pos;                      // the words follow line by line (floppy_line)
}

static void dma_finish(void) {
    uint32_t words = dsklen & 0x3FFF;
    if (dma_write && dma_drive >= 0) decode_write(dma_drive, dskpt, words);
    dskpt += words * 2;
    dma_on = false;
    rd_active = false;
    dma_end_frame = A.frame;
    amiga_set_intreq(INTF_DSKBLK);
}

void floppy_write(uint32_t reg, uint16_t v) {
    switch (reg) {
    case R_DSKPTH: dskpt = (dskpt & 0x0000FFFF) | ((uint32_t)(v & 0x1F) << 16); break;
    case R_DSKPTL: dskpt = (dskpt & 0xFFFF0000) | (v & 0xFFFE); break;
    case R_DSKSYNC: dsksync = v; break;
    case R_DSKLEN:
        dsklen_prev = dsklen;
        dsklen = v;
        if (!(v & 0x8000)) {
            if (dma_on) { abort_read(); dma_end_frame = A.frame; }
            dma_on = false;
            break;
        }
        if ((dsklen_prev & 0x8000) && (A.dmacon & (DMAF_MASTER | DMAF_DISK)) == (DMAF_MASTER | DMAF_DISK))
            dma_start();
        break;
    default: break;
    }
}

// frank-amiga: DSKBYTR on a timed track with no read running (the two-chip
// build's floppyByteReg): the bit under the head comes from the line's credit
// and the beam's place on the line (a colour clock is ~282 ns), so a program
// polling WORDEQUAL with disk DMA off sees each sync word go by - Copylock
// times them with a CIA (SWOS 96/97 waited for one for ever).  WORDEQUAL if
// the sync passed since the last read, BYTEREADY once a byte, the bytes on
// the grid of the last sync (Paula's byte counter restarts there).
static inline uint32_t trk_bit(uint32_t p) {
    return (uint32_t)(A.cfg.track[(p >> 4) % trk_words] >> (15 - (p & 15))) & 1u;
}

static uint16_t timed_bytr(uint16_t r) {
    static uint32_t last_pos, sync_end, last_byte_end;
    const uint32_t total = trk_words * 16u;
    uint32_t b = (rot_pos * 16u % total) >> 8;
    if (b >= (uint32_t)t_n) b = (uint32_t)t_n - 1u;
    const int32_t cell = t_cells[b] ? t_cells[b] : 2000;
    uint32_t pos = rot_pos * 16u + (uint32_t)((t_credit + (int32_t)amiga_hpos() * 282) / cell);
    pos %= total;
    const uint32_t from = last_pos <= pos && pos - last_pos <= 256u ? last_pos : (pos >= 256u ? pos - 256u : 0u);
    last_pos = pos;
    uint32_t w = 0;
    for (uint32_t p = from >= 15u ? from - 15u : 0u; p < pos; p++) {
        w = (w << 1 | trk_bit(p)) & 0xFFFFu;
        if (p >= from && p >= 15u && w == dsksync) {
            r |= 0x1000;                         // WORDEQUAL
            sync_end = p + 1u;
        }
    }
    const uint32_t off = (pos + 8u - sync_end % 8u) % 8u;
    const uint32_t byte_end = pos >= off ? pos - off : 0u;
    if (last_byte_end > total) last_byte_end = 0;
    if (byte_end != last_byte_end && byte_end >= 8u) {
        last_byte_end = byte_end;
        r |= 0x8000;                             // BYTEREADY
    }
    uint32_t byte = 0;
    for (uint32_t p = last_byte_end >= 8u ? last_byte_end - 8u : 0u; p < last_byte_end; p++)
        byte = byte << 1 | trk_bit(p);
    return (uint16_t)(r | (byte & 0xFF));
}

uint16_t floppy_read(uint32_t reg) {
    if (reg == R_DSKBYTR) {
        const uint16_t r = (uint16_t)((dma_on ? 0x4000 : 0) | (dma_write ? 0x2000 : 0));
        if (!dma_on && sel >= 0 && sel < ndrives && drv[sel].inserted && drv[sel].motor && timed(sel))
            return timed_bytr(r);
        return r;
    }
    return 0;
}

// A line of a timed track (floppy_line): in flash, not with the hot paths in
// SRAM - only Copylock's tracks take it, and the Z0's heap is that SRAM.
__attribute__((noinline)) static void timed_line(void) {
    // A timed track at its real speed: the read's words, or the head, as
    // the line's 64 us of cells allow; the index as the head passes the
    // track's start (Copylock times its last sector's sync to it).
    t_credit += T_LINE_NS;
    if (dma_on && rd_active && rd_seek) {
        const uint32_t total = trk_words * 16u;
        while (rd_seek) {
            const int32_t need = t_word_ns(rd_bit);
            if (t_credit < need) break;
            t_credit -= need;
            for (int k = 0; k < 16 && rd_seek; k++) {
                rd_win = rd_win << 1 | trk_bit(rd_bit);
                if (++rd_bit >= total) { rd_bit = 0; cia_flag(1); }   // the index, at the track's start
                if ((rd_win & 0xFFFFu) == dsksync) { rd_seek = false; amiga_set_intreq(INTF_DSKSYNC); }
            }
        }
        rot_pos = rd_bit / 16u;
        if (!rd_seek) last_sector = (uint8_t)(rot_pos / SECTOR_WORDS);
    }
    if (dma_on && rd_active && !rd_seek) {
        uint32_t n = rd_copied;
        uint32_t bit = rd_bit;
        const uint32_t total = trk_words * 16u;
        while (n < rd_words) {
            const int32_t need = t_word_ns(bit);
            if (t_credit < need) break;
            t_credit -= need;
            n++; bit += 16;
            if (bit % total < 16u) cia_flag(1);   // the head passed the index
        }
        rd_copy(n);
        if (rd_copied >= rd_words) dma_finish();
    } else if (!dma_on) {
        // Paula sees the sync words go by with or without DMA: DSKSYNC.
        static uint32_t window;
        for (;;) {
            const int32_t need = t_word_ns(rot_pos * 16u);
            if (t_credit < need) break;
            t_credit -= need;
            const uint16_t word = A.cfg.track[rot_pos];
            for (int k = 15; k >= 0; k--) {
                window = window << 1 | ((word >> k) & 1u);
                if ((window & 0xFFFFu) == dsksync) amiga_set_intreq(INTF_DSKSYNC);
            }
            if (++rot_pos >= trk_words) { rot_pos = 0; cia_flag(1); }   // the index, at the track's start
        }
    }
    if (t_credit > 2 * T_LINE_NS) t_credit = 2 * T_LINE_NS;   // a write, or a stall: no burst after
}

AMIGA_HOT void floppy_line(void) {
    for (int d = 0; d < NDRIVES; d++) {
        drive_t *dv = &drv[d];
        if (dv->inserted || dv->empty_lines >= SWAP_LINES) continue;
        if (++dv->empty_lines == SWAP_LINES && dv->pending) put_in(d, &dv->next);
    }
    // 32 us per word, 64 us per line.  Not while a read DMA is running: rd_copy
    // puts the head after the words handed over so far, `turbo` times as fast.
    // Turning on as well (the wait is `turbo`-scaled, the turning was not)
    // carried the head past the gap:
    // Hero Quest's loader reads a sector header, then "the sectors up to the gap",
    // then "the next sector" - expected to be sector 0 - and kept getting 2.
    const int hd = dma_on ? dma_drive : sel;
    if (!(dma_on && dma_write) && hd >= 0 && hd < ndrives && drv[hd].motor && drv[hd].inserted && timed(hd)) {
        timed_line();
        return;
    }
    if (!(dma_on && !dma_write)) rot_pos += 2;
    if (dma_on && dma_drive >= 0 && drv[dma_drive].inserted && drv[dma_drive].motor && dma_lines_left) {
        --dma_lines_left;
        if (rd_active) rd_copy(dma_lines_left ? (rd_lines - dma_lines_left) * 2 * turbo : rd_words);
        if (!dma_lines_left) dma_finish();
    }
    // One index pulse per revolution on CIA-B /FLAG while a selected drive spins
    // (`turbo` times as often during a transfer, as the transfer itself).
    if (sel >= 0 && sel < ndrives && drv[sel].motor && drv[sel].inserted) {
        index_lines += dma_on ? 2 * turbo : 2;
        if (index_lines >= trk_words) { index_lines -= trk_words; cia_flag(1); }
    }
}

// ---- drive mechanics (CIA-B port B) --------------------------------------------
void floppy_cia_prb(uint8_t prb) {
    uint8_t fall = prb_last & ~prb;
    for (int d = 0; d < NDRIVES; d++) {
        uint8_t sbit = (uint8_t)(0x08 << d);
        if (fall & sbit) drv[d].motor = !(prb & 0x80);   // /MTR latched on select
    }
    side = (prb & 0x04) ? 0 : 1;
    sel = -1;
    for (int d = 0; d < NDRIVES; d++)
        if (!(prb & (0x08 << d))) { sel = d; break; }
    if ((fall & 0x01) && sel >= 0) {               // /STEP pulse
        drive_t *dv = &drv[sel];
        if (sel < ndrives) snd_step = true;        // heard (floppy_sound), at its limits too
        if (prb & 0x02) { if (dv->cyl > 0) dv->cyl--; }            // DIR=1: outward
        else            { if (dv->cyl < CYLINDERS + 3) dv->cyl++; } // inward
        if (dv->inserted) dv->changed = false;
    }
    prb_last = prb;
}

void floppy_status(amiga_floppy_t *st) {
    const int d = !ndrives ? -1 : sel >= 0 ? sel : last_drive;   // no drives: Kickstart's probing is no access
    st->drive = (int8_t)d;
    st->cyl = d >= 0 ? drv[d].cyl : 0;
    st->side = (uint8_t)side;
    st->sector = last_sector;                    // where the last DMA started; 11: the gap
    st->motor = d >= 0 && drv[d].motor;
    st->dma = dma_on ? (dma_write ? 2 : 1) : 0;
    st->wrote = dma_write;
    st->idle = dma_on ? 0 : A.frame - dma_end_frame + 1;
}

// ---- the drive's noise (header comment) -------------------------------------------
// Resonators y = c1 y1 + c2 y2 + x in Q14 at AMIGA_AUDIO_RATE: c1 = 2 r cos(w),
// c2 = -r^2, r = exp(-1 / (fs * decay)).  An impulse of TICK_IN / THUMP_IN peaks
// at ~6500 together; the motor's noise is ~370 rms.  Levels: quiet halves it,
// loud doubles it.
#define TICK_C1   28426
#define TICK_C2   (-15701)
#define THUMP_C1  32499
#define THUMP_C2  (-16210)
#define TICK_IN   2000
#define THUMP_IN  300
#define MOTOR_LP  800                    // the noise's one-pole low-pass, Q14 (~250 Hz)
#define RING_OUT  (AMIGA_AUDIO_RATE / 25)   // 40 ms after a step its resonators are reset
// The hard disk: 1.3 kHz, 2.5 ms; a strike of HD_IN (the next cylinder) to
// HD_IN + HD_FAR (900 cylinders or more) peaks at ~1100 to ~4400.
#define HD_C1     31257
#define HD_C2     (-15971)
#define HD_IN     300
#define HD_FAR    900
#define HD_GAP    (AMIGA_AUDIO_RATE / 250)  // 4 ms from a strike to the next: blocks come faster than heads move

static uint8_t  snd_level;               // amiga_set_drive_sound
static int32_t  tick[2], thump[2];       // the resonators' last two outputs
static int32_t  motor_lp;
static uint32_t snd_seed = 0x2545F491u, snd_ring;
static int32_t  hd[2];
static uint32_t hd_ring;

void floppy_sound_hd(uint32_t cyls) {
    const uint16_t in = (uint16_t)(HD_IN + (cyls > HD_FAR ? HD_FAR : cyls));
    if (in > snd_hd) snd_hd = in;                // of the moves one strike waits for, the longest
}

void amiga_set_drive_sound(int level) {
    snd_level = (uint8_t)(level < 0 ? 0 : level > 3 ? 3 : level);
}

// frank-amiga: in flash, not with the hot paths in SRAM - off by default, and
// the Z0's heap is what SRAM the hot paths leave (420 bytes).
int32_t floppy_sound(void) {
    if (!snd_level) return 0;
    int32_t y = 0;
    if (snd_step || snd_ring) {
        const int32_t x1 = snd_step ? TICK_IN : 0, x2 = snd_step ? THUMP_IN : 0;
        if (snd_step) { snd_step = false; snd_ring = RING_OUT; }
        const int32_t t = ((TICK_C1 * tick[0] + TICK_C2 * tick[1]) >> 14) + x1;
        const int32_t h = ((THUMP_C1 * thump[0] + THUMP_C2 * thump[1]) >> 14) + x2;
        tick[1] = tick[0]; tick[0] = t;
        thump[1] = thump[0]; thump[0] = h;
        y = t + h;
        if (--snd_ring == 0) tick[0] = tick[1] = thump[0] = thump[1] = 0;
    }
    bool spin = false;
    for (int d = 0; d < ndrives; d++) spin |= drv[d].motor;
    if (spin) {
        snd_seed = snd_seed * 1664525u + 1013904223u;
        const int32_t n = (int32_t)(snd_seed >> 16) - 32768;
        motor_lp += ((n - motor_lp) * MOTOR_LP) >> 14;
        y += motor_lp >> 3;
    }
    if (snd_hd || hd_ring) {
        int32_t h = (HD_C1 * hd[0] + HD_C2 * hd[1]) >> 14;
        if (snd_hd && hd_ring <= RING_OUT - HD_GAP) { h += snd_hd; snd_hd = 0; hd_ring = RING_OUT; }
        hd[1] = hd[0]; hd[0] = h;
        y += h;
        if (--hd_ring == 0) hd[0] = hd[1] = 0;
    }
    return snd_level == 1 ? y >> 1 : snd_level == 3 ? y * 2 : y;
}

void floppy_set_drives(int n) {
    ndrives = n < 0 ? 0 : n > NDRIVES ? NDRIVES : n;   // 0: none, not even DF0 (the CD32)
}

uint8_t floppy_cia_pra(void) {
    uint8_t v = 0x3C;                          // /RDY /TK0 /WPRO /CHNG all high
    if (sel < 0 || sel >= ndrives) return v;   // nothing on that select line
    const drive_t *dv = &drv[sel];
    if (!dv->motor || dv->inserted) v &= ~0x20;   // motor off: the ID bit (1); on: ready
    if (dv->cyl == 0)              v &= ~0x10;
    if (dv->inserted && !dv->disk.write) v &= ~0x08;
    if (dv->changed)               v &= ~0x04;
    return v;
}

static void put_in(int d, const amiga_disk_t *disk) {
    drv[d].disk = *disk;
    drv[d].inserted = true;
    drv[d].changed = true;
    drv[d].pending = false;
    if (trk_drive == d) trk_drive = -1;
}

void floppy_eject(int d) {
    if (d < 0 || d >= NDRIVES) return;
    if (drv[d].inserted) drv[d].empty_lines = 0;
    drv[d].inserted = false;
    drv[d].pending = false;
    drv[d].changed = true;
    if (trk_drive == d) trk_drive = -1;
}

void floppy_insert(int d, const amiga_disk_t *disk) {
    if (d < 0 || d >= NDRIVES || !disk) return;
    if (drv[d].inserted) floppy_eject(d);
    if (drv[d].empty_lines >= SWAP_LINES) { put_in(d, disk); return; }
    drv[d].next = *disk;                      // a swap: out first, long enough to be seen
    drv[d].pending = true;
}

// Snapshots.  The disks are the platform's: before the load it put the
// snapshot's disks back (floppy_reset, run by the load, took any on its way in),
// so a drive's disk now is the one it held.  A drive that held a disk and has
// none now (the file is gone) is as if it was just ejected; a disk that was on
// its way in (a swap) is on its way in again, the time out kept.
void floppy_state(st_t *s) {
    for (int d = 0; d < NDRIVES; d++) {
        drive_t *dv = &drv[d];
        bool in = dv->inserted, pend = dv->pending;
        uint32_t empty = dv->empty_lines;
        st_bool(s, &in); st_bool(s, &pend); st_u32(s, &empty);
        st_bool(s, &dv->motor); st_bool(s, &dv->changed); st_u8(s, &dv->cyl);
        if (s->mode != ST_LOAD) continue;
        const bool have = dv->inserted;
        if (have && !in) {
            dv->next = dv->disk;
            dv->inserted = false;
            dv->pending = true;
            dv->empty_lines = empty;
        } else if (!have) {
            dv->pending = false;
            dv->empty_lines = in ? 0 : empty;
            if (in) dv->changed = true;
        } else {
            dv->empty_lines = empty;
        }
    }
    st_int(s, &ndrives);
    st_u8(s, &prb_last); st_int(s, &side); st_int(s, &sel);
    rot_pos %= trk_words;                                 // one number for one place
    st_u32(s, &rot_pos);
    st_u32(s, &dskpt); st_u16(s, &dsklen); st_u16(s, &dsklen_prev); st_u16(s, &dsksync);
    st_bool(s, &dma_on); st_bool(s, &dma_write); st_int(s, &dma_drive);
    st_u32(s, &dma_lines_left);
    st_u32(s, &rd_pos0); st_u32(s, &rd_words); st_u32(s, &rd_lines); st_bool(s, &rd_active);
    st_u32(s, &dma_end_frame);
    st_int(s, &last_drive); st_u8(s, &last_sector);
    st_u32(s, &index_lines);
    if (s->mode == ST_LOAD) {
        trk_drive = -1;                                   // encoded again from the image
        trk_words = TRACK_WORDS;
        if (ndrives < 0 || ndrives > NDRIVES) ndrives = 1;
        if (sel < -1 || sel >= NDRIVES) sel = -1;
        if (dma_drive < -1 || dma_drive >= NDRIVES) dma_drive = -1;
        if (dma_drive < 0) rd_active = false;
        rd_seek = false;                                  // a timed read's wait: as if it found its sync
        rot_pos %= trk_words;
        // A running read's words so far are in the saved chip RAM (the format
        // has no field for them: they follow from its time).  A flux read's
        // bit offset is not saved either: the next sync word realigns it.
        rd_copied = rd_active ? (rd_lines - dma_lines_left) * 2 * turbo : 0;
        if (rd_copied > rd_words) rd_copied = rd_words;
        rd_bit = (rd_pos0 + rd_copied) * 16u;
        rd_sync = (A.adkcon & 0x0400) != 0;
    }
}

void floppy_reset(void) {
    for (int d = 0; d < NDRIVES; d++) {
        drv[d].motor = false;
        drv[d].cyl = 0;
        drv[d].changed = true;
        // Kickstart starts from scratch: a disk on its way in is in, an empty
        // drive has been empty long enough.
        if (drv[d].pending) put_in(d, &drv[d].next);
        if (!drv[d].inserted) drv[d].empty_lines = SWAP_LINES;
    }
    prb_last = 0xFF; sel = -1; side = 0;
    dma_on = false; rd_active = false; dsklen = dsklen_prev = 0; dsksync = 0x4489;
    dma_end_frame = A.frame - 1000;             // no recent activity
    trk_drive = -1;
}
