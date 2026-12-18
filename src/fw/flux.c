// frank-amiga (one chip): flux and bit-cell disk images in the drives.
//
// An .ipf (SPS/CAPS) or .scp (SuperCard Pro) image gives the floppy its tracks
// as MFM words (amiga_disk_t.mfm, floppy.c), decoded when the head reaches a
// track (src/flux: the two-chip master's decoders). Read-only. Tracks whose
// bit cells vary (Rob Northen's Copylock) bring their cell times along
// (amiga_disk_t.cells): the floppy turns them at their real speed, as the
// two-chip build does.
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "flux.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "frank/platform.h"
#include "frank/psram.h"
#include "scp.h"

// The images' state (a FatFs file each, fast-seek maps, the IPF indexes) lives
// in PSRAM: frank-sdk's card driver bounces PSRAM buffers through SRAM.
static scp_t img[4] FRANK_PSRAM_BSS;
static ipf_t ipf_index[4] FRANK_PSRAM_BSS;
static scp_cells_t cells FRANK_PSRAM_BSS;
// Each drive's last track's cell times (the floppy reads them while that track
// is in its buffer; `cells` is the decoder's, reused by every decode).
static uint16_t trk_cells[4][SCP_CELL_BLOCKS] FRANK_PSRAM_BSS;
static int trk_ncells[4];
// The decoders' work areas (CMakeLists.txt points IPF_SCRATCH and SCP_FLUX_NOW /
// SCP_FLUX_BG here; on the two-chip master they are fixed PSRAM addresses): a
// track's flux is read whole (one revolution of an SCP track fits 256 KB), and
// one buffer serves both, there being no background decoding here.
uint8_t flux_scratch[8192] FRANK_PSRAM_BSS __attribute__((aligned(4)));
uint8_t flux_buffer[0x40000] FRANK_PSRAM_BSS __attribute__((aligned(4)));

static bool ends_with(const char *s, const char *ext) {
    const size_t n = strlen(s), m = strlen(ext);
    return n > m && !strcasecmp(s + n - m, ext);
}

bool flux_is_image(const char *path) { return ends_with(path, ".ipf") || ends_with(path, ".scp"); }

static uint32_t decode(scp_t *s, int track, uint16_t *dst, uint32_t max) {
    frank_watchdog_feed();                       // an SCP track is a few hundred KB of flux
    cells.n = 0;
    const uint32_t bytes = scp_track(s, track, (uint8_t *)dst, max * 2u, &cells);
    const uint32_t words = bytes / 2u;
    // the decoder's bytes are in disk order (big-endian words)
    for (uint32_t i = 0; i < words; i++) dst[i] = __builtin_bswap16(dst[i]);
    return words;
}

static uint32_t flux_mfm(void *ctx, int track, uint16_t *dst, uint32_t max) {
    scp_t *s = (scp_t *)ctx;
    const uint32_t words = decode(s, track, dst, max);
    const int d = (int)(s - img);
    const int n = cells.n <= SCP_CELL_BLOCKS ? cells.n : SCP_CELL_BLOCKS;
    if (n) memcpy(trk_cells[d], cells.ns, (size_t)n * 2u);
    trk_ncells[d] = n;
    if (n) printf("flux df%d track %d: timed, %d cells, spread %u/1000\n", d, track, n, (unsigned)cells.spread);
    return words;
}

static const uint16_t *flux_cells(void *ctx, int *n) {
    const int d = (int)((scp_t *)ctx - img);
    *n = trk_ncells[d];
    return *n ? trk_cells[d] : NULL;
}

bool flux_open(int d, const char *path, amiga_disk_t *disk) {
    if (d < 0 || d > 3) return false;
    scp_close(&img[d]);
    if (!scp_open(&img[d], path, &ipf_index[d])) return false;
    memset(disk, 0, sizeof *disk);
    disk->mfm = flux_mfm;
    disk->cells = flux_cells;
    disk->ctx = &img[d];
    disk->size = 901120;
    return true;
}

void flux_close(int d) {
    if (d >= 0 && d <= 3) scp_close(&img[d]);
}

// The console's `flux D T`: track T of drive D's image, decoded - its length
// and the sync words in it at any bit (what the floppy's DMA would find).
void flux_probe(int d, int track, uint16_t *buf, uint32_t max) {
    if (d < 0 || d > 3) return;
    const uint32_t n = decode(&img[d], track, buf, max);   // the floppy's cell times kept
    uint32_t syncs = 0, aligned = 0;
    for (uint32_t b = 0; n && b < n * 16u; b++) {
        const uint32_t w = (b >> 4) % n, o = b & 15;
        const uint32_t v = (uint32_t)buf[w] << 16 | buf[w + 1 < n ? w + 1 : 0];
        if ((uint16_t)(v >> (16 - o)) == 0x4489) { syncs++; if (!o) aligned++; }
    }
    printf("flux df%d track %d: %lu words, %lu syncs 4489 (%lu word-aligned), first %04x %04x %04x %04x\n",
           d, track, (unsigned long)n, (unsigned long)syncs, (unsigned long)aligned,
           n ? buf[0] : 0, n ? buf[1] : 0, n ? buf[2] : 0, n ? buf[3] : 0);
}
