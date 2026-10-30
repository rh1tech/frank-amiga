/*
 * frank-amiga — slave: the IDE drive's hard-disk image (Gayle, omega/Gayle.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The image stays on the master's microSD card; this side keeps blocks of
 * it (LINK_HDF_BLOCK bytes) in PSRAM as the Amiga reads them. A read of a
 * block not here makes the drive busy and asks the master for it
 * (LINK_STREAM_WORDS_HDF, then HDFREQ/HDFDATA, link_proto.h); the block's
 * arrival lets the transfer go on (gayleService()). Writes go to the cached
 * block and into a queue the master empties onto the card.
 *
 * PSRAM: the DF1 image's area (BOARD_MAP_DF1_ADF_OFFSET, 1 MB), unused with
 * a hard disk (the master then gives DF1 no image): HDF_LINES blocks, then
 * the write queue's sectors. Everything here runs on core 1: the IDE
 * registers are the CPU's accesses, the link is its pump.
 */
#include <string.h>
#include <stdint.h>

#include "pico/stdlib.h"
#include "hardware/timer.h"
#include "board_config.h"
#include "link_proto.h"
#include "hdf.h"
#include "../omega/Gayle.h"

#define SECTOR 512u
#define BLOCK_SECTORS (LINK_HDF_BLOCK / SECTOR)
#define HDF_LINES 240u                  /* 960 KB of blocks */
#define WQ_SECTORS 128u                 /* 64 KB of written sectors */
#define NO_BLOCK 0xFFFFFFFFu

static uint8_t *line_data(uint32_t line) {
    return (uint8_t *)(0x11000000u + BOARD_MAP_DF1_ADF_OFFSET) + line * LINK_HDF_BLOCK;
}
static uint8_t *wq_data(uint32_t i) {
    return line_data(HDF_LINES) + (i % WQ_SECTORS) * SECTOR;
}

static uint32_t sectors;                /* 0: no drive */
static uint32_t tag[HDF_LINES];         /* block + 1 held by each line, 0: none */
static uint32_t want = NO_BLOCK;        /* the block asked for */
static uint32_t wq_lba[WQ_SECTORS];
static uint32_t wq_head, wq_tail;       /* written sectors not yet on the card */
static uint8_t buffer[SECTOR];
volatile uint32_t hdf_fetches, hdf_writes;
volatile uint32_t hdf_wait_us_max, hdf_wait_us_sum, hdf_reqs;   /* want -> block */
static uint32_t want_t0;

void hdf_init(uint32_t image_sectors) {
    sectors = image_sectors;
    memset(tag, 0, sizeof tag);
    want = NO_BLOCK;
    wq_head = wq_tail = 0;
}

uint32_t gayleDiskSectors(void) { return sectors; }
uint8_t *gayleDiskBuffer(void) { return buffer; }

static bool held(uint32_t block) {
    return tag[block % HDF_LINES] == block + 1u;
}

int gayleDiskReady(uint32_t lba, uint32_t n) {
    if (!n) n = 1;
    for (uint32_t b = lba / BLOCK_SECTORS; b <= (lba + n - 1u) / BLOCK_SECTORS; b++) {
        if (b * BLOCK_SECTORS >= sectors) break;
        if (!held(b)) {
            if (want == NO_BLOCK) { want = b; want_t0 = timer_hw->timerawl; }
            return 0;
        }
    }
    return 1;
}

int gayleDiskRead(uint32_t lba, uint8_t *dst) {
    const uint32_t b = lba / BLOCK_SECTORS;
    if (lba >= sectors || !held(b)) return -1;
    memcpy(dst, line_data(b % HDF_LINES) + (lba % BLOCK_SECTORS) * SECTOR, SECTOR);
    return 0;
}

int gayleDiskWrite(uint32_t lba, const uint8_t *src) {
    if (lba >= sectors || wq_head - wq_tail >= WQ_SECTORS) return -1;
    const uint32_t b = lba / BLOCK_SECTORS;
    if (held(b))
        memcpy(line_data(b % HDF_LINES) + (lba % BLOCK_SECTORS) * SECTOR, src, SECTOR);
    wq_lba[wq_head % WQ_SECTORS] = lba;
    memcpy(wq_data(wq_head), src, SECTOR);
    wq_head++;
    hdf_writes++;
    return 0;
}

bool hdf_wanted(void) {
    return sectors && (want != NO_BLOCK || wq_head != wq_tail);
}

/* HDFREQ: what to do; a written sector goes out right after the ack. */
uint32_t hdf_request(uint32_t *arg, const uint8_t **sector) {
    hdf_reqs++;
    if (wq_head != wq_tail) {
        *arg = wq_lba[wq_tail % WQ_SECTORS];
        *sector = wq_data(wq_tail);
        return 2;
    }
    if (want != NO_BLOCK) {
        *arg = want;
        return 1;
    }
    return 0;
}

void hdf_sector_sent(void) {
    if (wq_head != wq_tail) wq_tail++;
}

/* HDFDATA: a block from the card. Sectors written since (still queued)
 * are newer than the card's: they go back over it. */
void hdf_block(uint32_t block, const uint8_t *data) {
    const uint32_t line = block % HDF_LINES;
    uint8_t *d = line_data(line);
    memcpy(d, data, LINK_HDF_BLOCK);
    for (uint32_t i = wq_tail; i != wq_head; i++) {
        const uint32_t lba = wq_lba[i % WQ_SECTORS];
        if (lba / BLOCK_SECTORS == block)
            memcpy(d + (lba % BLOCK_SECTORS) * SECTOR, wq_data(i), SECTOR);
    }
    tag[line] = block + 1u;
    if (want == block) {
        const uint32_t us = timer_hw->timerawl - want_t0;
        hdf_wait_us_sum += us;
        if (us > hdf_wait_us_max) hdf_wait_us_max = us;
        want = NO_BLOCK;
    }
    hdf_fetches++;
    gayleService();
}
