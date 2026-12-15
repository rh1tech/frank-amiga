/*
 * Host test of src/amiga/ide.c with disks past 4 GB, driven through the IDE
 * registers as Kickstart does. No hardware: a fake disk records the byte
 * offsets ide.c asks for.
 *
 *   gcc -std=gnu11 -ffunction-sections -Wl,--gc-sections -w \
 *       -Isrc/amiga -Isrc/musashi -Isrc/musashi/gen \
 *       tools/ide_large_test.c src/amiga/ide.c -o /tmp/ide_large_test && /tmp/ide_large_test
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include "amiga_int.h"

__typeof__(A) A;

static uint64_t disk_bytes, last_read_off, last_write_off;
static uint32_t rdb_c, rdb_h, rdb_s;   /* 0: no RDB */
static int fails;

static void put32(uint8_t *p, uint32_t v) { p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v; }
/* the offset type follows amiga_disk_t, whatever it is */
static int rd(void *ctx, __typeof__(((amiga_disk_t *)0)->size) off, void *dst, uint32_t len) {
    (void)ctx; memset(dst, 0, len);
    last_read_off = off;
    if (off == 0 && rdb_c) { memcpy(dst, "RDSK", 4); put32((uint8_t*)dst+64, rdb_c); put32((uint8_t*)dst+68, rdb_s); put32((uint8_t*)dst+72, rdb_h); }
    else if (off) put32(dst, (uint32_t)(off / 512));   /* each block holds its number */
    return 0;
}
static int wr(void *ctx, __typeof__(((amiga_disk_t *)0)->size) off, const void *src, uint32_t len) {
    (void)ctx; (void)src; (void)len; last_write_off = off; return 0;
}

#define CHECK(name, got, want) do { uint64_t g_=(got), w_=(want); if (g_!=w_) { fails++; printf("FAIL %-34s got %" PRIu64 ", want %" PRIu64 "\n", name, g_, w_); } else printf("ok   %s\n", name); } while (0)

static void insert(uint64_t bytes, uint32_t c, uint32_t h, uint32_t s) {
    disk_bytes = bytes; rdb_c = c; rdb_h = h; rdb_s = s;
    amiga_disk_t d; memset(&d, 0, sizeof d);
    d.read = rd; d.write = wr; d.size = bytes;
    ide_insert(0, &d); ide_reset();
}
static void settle(void) { for (int i = 0; i < 8; i++) ide_line(); }
static void sector_data(uint16_t *w) { for (int i = 0; i < 256; i++) w[i] = ide_read_data(); settle(); }
static void lba_cmd(uint32_t lba, uint8_t cmd) {
    ide_write(2, 1); ide_write(3, lba & 255); ide_write(4, lba >> 8 & 255); ide_write(5, lba >> 16 & 255);
    ide_write(6, 0xE0 | (lba >> 24 & 15)); ide_write(7, cmd); settle();
}
static uint32_t identify_lba_blocks(void) {
    uint16_t w[256]; ide_write(6, 0xA0); ide_write(7, 0xEC); settle(); sector_data(w);
    /* words 60-61, byte-swapped on the data port */
    return (uint32_t)(uint16_t)(w[60] >> 8 | w[60] << 8) | (uint32_t)(uint16_t)(w[61] >> 8 | w[61] << 8) << 16;
}
static void check_rw(const char *tag, uint32_t lba) {
    char n[64]; uint16_t w[256];
    last_read_off = 0; lba_cmd(lba, 0x20); sector_data(w);
    snprintf(n, sizeof n, "%s: read offset", tag);  CHECK(n, last_read_off, (uint64_t)lba * 512);
    snprintf(n, sizeof n, "%s: read data", tag);    CHECK(n, (uint32_t)w[0] << 16 | w[1], lba);
    last_write_off = 0; lba_cmd(lba, 0x30);
    for (int i = 0; i < 256; i++) ide_write_data(0x55AA);
    settle();
    snprintf(n, sizeof n, "%s: write offset", tag); CHECK(n, last_write_off, (uint64_t)lba * 512);
}

int main(void) {
    const uint64_t MiB = 1u << 20, GiB = 1u << 30;

    insert(512 * MiB, 1040, 16, 63);                     /* as before: a small disk */
    CHECK("512 MB: identify blocks", identify_lba_blocks(), 1040u * 16 * 63);
    check_rw("512 MB", 1000000);

    const uint64_t av = 15799762944ull;                  /* AmigaVision.hdf */
    const uint32_t cyl = (uint32_t)(av / 512 / (16 * 63));
    insert(av, cyl, 16, 63);
    CHECK("15.8 GB: identify blocks", identify_lba_blocks(), (uint64_t)cyl * 16 * 63);
    check_rw("15.8 GB, below 4 GB", 1000000);
    check_rw("15.8 GB, just past 4 GB", 8388608 + 5);
    check_rw("15.8 GB, near the end", cyl * 16 * 63 - 1);

    /* CHS past 4 GB: cylinder 20000, head 3, sector 7 */
    { uint16_t w[256]; const uint32_t lba = (20000u * 16 + 3) * 63 + 6;
      last_read_off = 0; ide_write(2, 1); ide_write(3, 7); ide_write(4, 20000 & 255); ide_write(5, 20000 >> 8);
      ide_write(6, 0xA3); ide_write(7, 0x20); settle(); sector_data(w);
      CHECK("15.8 GB, CHS: read offset", last_read_off, (uint64_t)lba * 512); }

    insert(40 * GiB, 0, 0, 0);                           /* past CHS's 31.5 GB */
    CHECK("40 GB: identify blocks", identify_lba_blocks(), 40 * GiB / 512);
    check_rw("40 GB, near the end", (uint32_t)(40 * GiB / 512 - 1));

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
