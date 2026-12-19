/*
 * frank-amiga (one chip) — the performance meter and the drive icon.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * After pico-amiga's UiStats.cpp: the core hands each overlay row
 * (amiga_set_overlay_rows) to stats_row() before it reaches the
 * framebuffer, so the scan-out never shows a row without its overlay. A
 * row is first made DIRECT (12-bit colour per lowres pixel), then drawn on.
 *   the meter (settings: Display): "50.0 fps 12.3 ms" in the top left
 *     corner of the picture the video mode shows, the frame time the
 *     emulation took, red when it ran over 20 ms;
 *   the drive icon: a floppy in the top right corner while a disk DMA
 *     runs (and a second after), a hard disk's while the IDE port works;
 *   a notice (stats_notice): what a hotkey did - Win+F2, Win+J, Win+M - in a
 *     line at the top centre for 1.5 s, over the running Amiga (pico-amiga's).
 */
#include "stats.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "fw_main.h"
#include "settings.h"
#include "ui_font.h"
#include "video.h"

static char text[24];
static volatile bool meter_on, icon_fd, icon_hd;
static uint16_t meter_col;
static int top_row, left_col, right_col;
static char note[32];
static volatile bool note_on;
static uint32_t note_until;          /* time_us_32() it goes at (time: a warp runs frames fast) */
static int note_col;

#define METER_H UI_FONT_H
#define ICON_H 8
#define NOTE_US 1500000u

static const char *const kFloppy[ICON_H] = {
    "BBBBBBB.", "BB...BBB", "BB...BBB", "BBBBBBBB",
    "BLLLLLLB", "BLLLLLLB", "BLLLLLLB", "BBBBBBBB",
};
static const char *const kHdd[ICON_H] = {
    "........", "BBBBBBBB", "BLLLLLLB", "BBBBBBBB",
    "BBBBBBBB", "BBBBBAAB", "BBBBBBBB", "........",
};

void stats_notice(const char *msg) {
    snprintf(note, sizeof note, "%s", msg);
    const video_window_t *w = video_window();
    note_col = w->col + (w->cols - 6 * (int)strlen(note)) / 2;
    if (note_col < 0) note_col = 0;
    note_until = time_us_32() + NOTE_US;
    note_on = true;
}
bool stats_active(void) { return meter_on; }

// A row made DIRECT in place: each lowres column the first hires pixel of its
// pair (field 0's of a LACE4 row), as amiga_fb_line shows it.  IDX8 goes
// forwards (column x reads byte 2x before writing bytes 2x and 2x + 1), LACE4
// backwards (it reads byte x, below the bytes 2x and up already written).
// Expanded through a PSRAM line and read back, as up to 2.03, a row took
// 130-220 us of core 1, which builds the PIO HDMI lines between such steps two
// ahead (32 us a line): with the meter or the drive icon up, ~100 lines a
// second went out late and the sink lost the picture (Z0, loading Workbench).
static uint16_t *__not_in_flash_func(to_direct)(amiga_row_t *r) {
    uint16_t *const d = r->px.rgb;
    if (r->mode == AMIGA_ROW_IDX8) {
        for (int x = 0; x < AMIGA_FB_W; x++) d[x] = r->pal[r->px.idx[2 * x] & 63];
    } else if (r->mode == AMIGA_ROW_LACE4) {
        for (int x = AMIGA_FB_W - 1; x >= 0; x--) d[x] = r->pal[r->px.nib[0][x] >> 4];
    }
    r->mode = AMIGA_ROW_DIRECT;
    return d;
}

void __not_in_flash_func(stats_row)(void *ctx, int row, amiga_row_t *r) {
    (void)ctx;
    const int y = row - top_row;
    const bool m = meter_on && y >= 0 && y < METER_H;
    const bool fd = icon_fd && y >= 1 && y < 1 + ICON_H;
    const bool hd = icon_hd && y >= 1 && y < 1 + ICON_H;
    const bool nt = note_on && y >= 0 && y < METER_H;
    if (!m && !fd && !hd && !nt) return;
    uint16_t *const d = to_direct(r);
    if (nt) {
        int x = note_col;
        for (const char *s = note; *s && x + 6 < AMIGA_FB_W; s++, x += 6) {
            const uint8_t bits = ui_glyph(*s)[y];
            for (int i = 0; i < 6; i++)
                d[x + i] = bits & (0x20 >> i) ? 0xFFF : (uint16_t)((d[x + i] >> 2) & 0x333);
        }
    }
    if (m) {
        int x = left_col;
        for (const char *s = text; *s && x + 6 < AMIGA_FB_W; s++, x += 6) {
            const uint8_t bits = ui_glyph(*s)[y];
            for (int i = 0; i < 6; i++) {
                if (bits & (0x20 >> i)) d[x + i] = meter_col;
                else if (i < 6) d[x + i] = (uint16_t)((d[x + i] >> 2) & 0x333);   /* a dark backing */
            }
        }
    }
    if (fd || hd) {
        int x0 = right_col - 9;
        if (fd) {
            const char *g = kFloppy[y - 1];
            for (int i = 0; i < 8; i++)
                if (g[i] != '.') d[x0 + i] = g[i] == 'B' ? 0x26C : 0xEEE;
            x0 -= 11;
        }
        if (hd) {
            const char *g = kHdd[y - 1];
            for (int i = 0; i < 8; i++)
                if (g[i] != '.') d[x0 + i] = g[i] == 'B' ? 0x555 : g[i] == 'A' ? 0x2E2 : 0xCCC;
        }
    }
}

void stats_frame(uint32_t emu_us, bool skipped) {
    const video_window_t *w = video_window();
    top_row = w->row + 2;
    left_col = w->col + 2;
    right_col = w->col + w->cols - 2;
    if (note_on && (int32_t)(time_us_32() - note_until) >= 0) note_on = false;
    meter_on = settings_meter();
    if (meter_on) {
        static uint32_t acc, n, drawn;
        acc += emu_us;
        if (!skipped) drawn++;
        if (++n >= 25) {             /* twice a second: drawn / emulated frames a second */
            const uint32_t f = fw_fps10(), us = acc / n;
            snprintf(text, sizeof text, "%2u/%2u fps %2u.%u ms", (unsigned)(drawn * 2), (unsigned)((f + 5) / 10),
                     (unsigned)(us / 1000), (unsigned)(us % 1000 / 100));

            meter_col = us > 20000 || drawn * 2 < 48 ? 0xF44 : 0xFFF;
            drawn = 0;
            acc = n = 0;
        }
    }
    amiga_floppy_t fl;
    amiga_floppy_status(&fl);
    amiga_ide_t ide;
    amiga_ide_status(&ide);
    icon_fd = settings_disk_led() && fl.drive >= 0 && (fl.dma || fl.idle < 50);
    icon_hd = settings_disk_led() && ide.present && (ide.busy || ide.idle < 25);
    const int y0 = top_row, y1 = top_row + METER_H;
    const bool any = meter_on || icon_fd || icon_hd || note_on;
    amiga_set_overlay_rows(0, any ? y0 : 0, any ? y1 : 0);
}
