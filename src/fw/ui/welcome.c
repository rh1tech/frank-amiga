/*
 * frank-amiga (one chip) — the power-on screen.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A Workbench 1.3 screen (its blue, white, black and orange, Topaz in
 * hires) with a window of what this board will run - the model, the
 * Kickstart, the disks, the board, the clocks - and the Boing ball
 * bouncing beside it, the Amiga's first demo. About five seconds; any key
 * cuts it short. The menus' surface (vga.c) carries it, with its own pens.
 *
 * Without a Kickstart (no built-in ROM, none on the card) the same screen
 * says what to put where and stays: the console keeps running, so a ROM can
 * be uploaded (tools/upload.py) and the board restarted.
 */
#include "welcome.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"

#include "frank/platform.h"
#include "audio_out.h"
#include "fw_main.h"
#include "input.h"
#include "machine.h"
#include "ui_font.h"
#include "ui_gfx.h"
#include "vga.h"
#include "video.h"

/* the screen's pens */
enum { P_BLUE, P_WHITE, P_BLACK, P_ORANGE, P_RED, P_BWHITE, P_SHADOW, P_GRID, P_DIM };
static const uint16_t pens[16] = {
    0x005A,   /* P_BLUE    Workbench 1.3's background */
    0x0FFF,   /* P_WHITE */
    0x0002,   /* P_BLACK   its near-black */
    0x0F80,   /* P_ORANGE */
    0x0E11,   /* P_RED     the ball */
    0x0FFF,   /* P_BWHITE  the ball */
    0x0038,   /* P_SHADOW  the ball's shadow on the blue */
    0x037B,   /* P_GRID    the floor's lines */
    0x09BE,   /* P_DIM     quieter text */
};

static void fill(int x, int y, int w, int h, int c) { ui_fill(x, y, w, h, (ui_color_t)c); }
static int text(int x, int y, const char *s, int c) { return ui_text_clip(x, y, 412 - x, s, (ui_color_t)c); }

/* Workbench 1.3's screen title bar: white, the title in blue, the depth
 * gadgets at the right. */
static void title_bar(const char *title) {
    fill(0, 0, VGA_UI_W, UI_FONT_H + 1, P_WHITE);
    text(4, 1, title, P_BLUE);
    const int gx = VGA_UI_W - 46;
    fill(gx, 1, 20, UI_FONT_H - 1, P_BLUE);
    fill(gx + 3, 3, 9, 5, P_WHITE);
    fill(gx + 23, 1, 20, UI_FONT_H - 1, P_BLUE);
    fill(gx + 30, 3, 9, 5, P_BLACK);
    fill(gx + 26, 5, 9, 4, P_WHITE);
    fill(0, UI_FONT_H + 1, VGA_UI_W, 1, P_BLUE);
}

/* A 1.3 window: a white frame, the title bar white with the title in blue,
 * the close gadget at the left and the depth gadgets at the right. */
static void window(int x, int y, int w, int h, const char *title) {
    fill(x, y, w, h, P_BLUE);
    fill(x, y, w, UI_FONT_H + 2, P_WHITE);
    /* the drag bar's stripes, as 1.3 draws an active window's */
    for (int sy = y + 2; sy < y + UI_FONT_H; sy += 2) fill(x + 26, sy, w - 74, 1, P_ORANGE);
    const int tw = ui_text_width(title) + 8;
    fill(x + 30, y + 1, tw, UI_FONT_H, P_WHITE);
    text(x + 34, y + 1, title, P_BLUE);
    fill(x + 2, y + 1, 18, UI_FONT_H, P_BLUE);           /* close */
    fill(x + 8, y + 4, 6, 4, P_WHITE);
    fill(x + w - 42, y + 1, 18, UI_FONT_H, P_BLUE);      /* depth */
    fill(x + w - 38, y + 3, 8, 4, P_WHITE);
    fill(x + w - 20, y + 1, 18, UI_FONT_H, P_BLUE);
    fill(x + w - 14, y + 5, 8, 4, P_BLACK);
    fill(x, y, 2, h, P_WHITE);
    fill(x + w - 2, y, 2, h, P_WHITE);
    fill(x, y + h - 1, w, 1, P_WHITE);
}

/* ── the Boing ball ──────────────────────────────────────────────────── */

/* Hires pixels are one output pixel wide and rows two lines tall: a round
 * ball is twice as wide in pixels as it is tall in rows. */
#define BALL_RY 30
#define BALL_RX 60
#define AREA_X0 424
#define AREA_X1 (VGA_UI_W - 8)
#define FLOOR_Y 236

static int ball_x, ball_y;           /* the centre last drawn, 0 = none */

static void floor_grid(void) {
    for (int x = AREA_X0; x <= AREA_X1; x += 24) fill(x, 120, 1, FLOOR_Y - 120 + 4, P_GRID);
    for (int y = 120; y <= FLOOR_Y + 4; y += 12) fill(AREA_X0, y, AREA_X1 - AREA_X0 + 1, 1, P_GRID);
}

static void ball_erase(void) {
    if (!ball_x) return;
    const int x0 = ball_x - BALL_RX - 2, y0 = ball_y - BALL_RY - 1;
    fill(x0, y0, 2 * BALL_RX + 20, 2 * BALL_RY + 3, P_BLUE);
    /* the grid back under it */
    for (int x = AREA_X0; x <= AREA_X1; x += 24)
        if (x >= x0 && x < x0 + 2 * BALL_RX + 20) {
            int ya = y0 < 120 ? 120 : y0, yb = y0 + 2 * BALL_RY + 3;
            if (yb > FLOOR_Y + 5) yb = FLOOR_Y + 5;
            if (yb > ya) fill(x, ya, 1, yb - ya, P_GRID);
        }
    for (int y = 120; y <= FLOOR_Y + 4; y += 12)
        if (y >= y0 && y < y0 + 2 * BALL_RY + 3) {
            int xa = x0 < AREA_X0 ? AREA_X0 : x0, xb = x0 + 2 * BALL_RX + 20;
            if (xb > AREA_X1 + 1) xb = AREA_X1 + 1;
            if (xb > xa) fill(xa, y, xb - xa, 1, P_GRID);
        }
}

static void ball_draw(int cx, int cy, float spin) {
    const float tilt = -0.30f, ct = cosf(tilt), st = sinf(tilt);
    const float band = 3.14159265f / 8.0f;
    for (int dy = -BALL_RY; dy <= BALL_RY; dy++) {
        const float ny = (float)dy / BALL_RY;
        for (int dx = -BALL_RX; dx <= BALL_RX; dx++) {
            const float nx = (float)dx / BALL_RX;
            const float r2 = nx * nx + ny * ny;
            if (r2 > 1.0f) continue;
            const int sx = cx + dx + 12, sy = cy + dy;   /* the shadow, to the right */
            if (sx <= AREA_X1) ui_px(sx, sy, (ui_color_t)P_SHADOW);
        }
    }
    for (int dy = -BALL_RY; dy <= BALL_RY; dy++) {
        const float ny = (float)dy / BALL_RY;
        for (int dx = -BALL_RX; dx <= BALL_RX; dx++) {
            const float nx = (float)dx / BALL_RX;
            const float r2 = nx * nx + ny * ny;
            if (r2 > 1.0f) continue;
            const float nz = sqrtf(1.0f - r2);
            const float tx = nx * ct - ny * st, ty = nx * st + ny * ct;
            const float lon = atan2f(tx, nz) + spin, lat = asinf(ty);
            const int cell = (int)floorf(lon / band) + (int)floorf(lat / band) + 64;
            ui_px(cx + dx, cy + dy, (ui_color_t)((cell & 1) ? P_RED : P_BWHITE));
        }
    }
    ball_x = cx;
    ball_y = cy;
}

/* ── the screen ──────────────────────────────────────────────────────── */

static const char *base(const char *p) {
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

static void facts(int x, int y, bool card) {
    char line[96];
    const int dy = UI_FONT_H + 3;
    snprintf(line, sizeof line, "Amiga emulator for the RP2350, " FW_VERSION);
    text(x, y, line, P_ORANGE);
    y += dy + 4;
    snprintf(line, sizeof line, "Machine    %s", machine_model_desc(machine_model()));
    { char *p = strstr(line, ", Gayle"); if (p) strcpy(p, ")"); }
    text(x, y, line, P_WHITE); y += dy;
    snprintf(line, sizeof line, "Kickstart  %s", machine_rom_name());
    text(x, y, line, P_WHITE); y += dy;
    for (int d = 0; d < 2; d++) {
        const char *p = machine_disk(d);
        snprintf(line, sizeof line, "DF%d:       %s", d, p[0] ? base(p) : "(empty)");
        text(x, y, line, p[0] ? P_WHITE : P_DIM); y += dy;
    }
    if (machine_hdf(0)[0]) {
        snprintf(line, sizeof line, "DH0:       %s", base(machine_hdf(0)));
        text(x, y, line, P_WHITE); y += dy;
    }
    y += 4;
    snprintf(line, sizeof line, "Board      " "FRANK " FRANK_BOARD_ID ", %u MHz, PSRAM %u MB",
             (unsigned)(clock_get_hz(clk_sys) / 1000000u), (unsigned)(frank_psram_size() >> 20));
    text(x, y, line, P_DIM); y += dy;
    const video_timing_t *t = video_timing();
    snprintf(line, sizeof line, "Video      %s %ux%u %u Hz, sound %s", video_out_name(),
             (unsigned)t->h_active, (unsigned)t->v_active, (unsigned)t->hz, audio_out_name());
    text(x, y, line, P_DIM); y += dy;
    text(x, y, card ? "Card       /amiga" : "Card       none", P_DIM);
}

static void keys_line(int y, bool blink) {
    fill(16, y, 392, UI_FONT_H, P_BLUE);
    if (!blink) return;
    static const char *const k[] = { "F11", "Files", "F12", "Settings", "Insert", "Help key" };
    int x = 24;
    for (int i = 0; i < 6; i++) {   /* ui_text returns the advance */
        x += text(x, y, k[i], i & 1 ? P_WHITE : P_ORANGE);
        x += i & 1 ? 24 : 8;
    }
}

static void screen(bool card, const char *notice) {
    vga_set_palette(pens);
    vga_set_mode(VGA_MODE_UI);
    fill(0, 0, VGA_UI_W, VGA_UI_H, P_BLUE);
    char t[64];
    snprintf(t, sizeof t, "frank-amiga %s   %s", FW_VERSION, "FRANK " FRANK_BOARD_ID);
    title_bar(t);
    window(12, 22, 404, 196, "frank-amiga");
    facts(24, 40, card);
    if (notice) {
        fill(16, 186, 396, 2 * (UI_FONT_H + 2) + 4, P_BLUE);
        const char *nl = strchr(notice, '\n');
        char first[64];
        snprintf(first, sizeof first, "%.*s", nl ? (int)(nl - notice) : 63, notice);
        text(24, 188, first, P_ORANGE);
        if (nl) text(24, 188 + UI_FONT_H + 2, nl + 1, P_ORANGE);
    }
    floor_grid();
}

void welcome_show(bool card) {
    screen(card, NULL);
    const uint32_t t0 = to_ms_since_boot(get_absolute_time());
    float x = AREA_X0 + BALL_RX + 4, vx = 2.2f, y = 70, vy = 0, spin = 0;
    int last_blink = -1;
    for (;;) {
        const uint32_t ms = to_ms_since_boot(get_absolute_time()) - t0;
        if (ms > 6000) break;
        fw_service();
        bool shift;
        if (input_ui_key(&shift) >= 0) break;
        /* a bounce: gravity, the floor, the walls */
        vy += 0.55f;
        y += vy;
        if (y > FLOOR_Y - BALL_RY) { y = FLOOR_Y - BALL_RY; vy = -10.5f; }
        x += vx;
        if (x > AREA_X1 - BALL_RX - 14 || x < AREA_X0 + BALL_RX + 2) vx = -vx;
        spin += vx > 0 ? 0.12f : -0.12f;
        ball_erase();
        ball_draw((int)x, (int)y, spin);
        if (last_blink < 0) { keys_line(200, true); last_blink = 0; }
        vga_ui_present();
        sleep_ms(20);
    }
    ball_x = 0;
    input_release_all();
    vga_set_mode(VGA_MODE_AMIGA);
    vga_set_palette(NULL);
}

void welcome_no_rom(bool card) {
    screen(card, card ? "No Kickstart: put a 256 or 512 KB ROM image into\n/amiga/kick/ and pick it in F12 Machine."
                      : "No card and no built-in Kickstart: insert a card\nwith a ROM image in /amiga/kick/.");
    float spin = 0;
    for (;;) {
        fw_service();
        ball_erase();
        ball_draw(AREA_X0 + BALL_RX + 40, FLOOR_Y - BALL_RY, spin);
        spin += 0.06f;
        vga_ui_present();
        sleep_ms(40);
    }
}
