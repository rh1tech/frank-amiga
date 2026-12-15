/*
 * frank-amiga — the power-on screen and the no-Kickstart requester, in
 * frank-nes's look (its welcome's falling letters) with the Amiga's own:
 * Topaz, Workbench 1.3's orange, the Boing ball.
 *
 * About five seconds; any key cuts it short. Each frame the ball's
 * rectangle (and while they fall, the letters') is composed in the back
 * layer and shown after the vertical blank.
 *
 * Without a Kickstart (no card, none on it) welcome_error says so on the
 * menus' page and offers AROS (built in), and comes back every second for
 * main to look at the card again.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "welcome.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "input.h"
#include "machine.h"
#include "menu_session.h"
#include "page.h"
#include "pico/stdlib.h"
#include "frank/platform.h"

#define SCALE 6
#define LOGO_Y 92                       /* the letters' top, landed */
#define LOGO_H (10 * SCALE)
#define LOGO_RECT 0, 0, 640, LOGO_Y + LOGO_H + 8
#define BAR_Y (LOGO_Y + LOGO_H + 14)
#define TAG_Y (BAR_Y + 34)
#define DROP 26                         /* frames a letter takes to land */
#define STAGGER 4                       /* frames between letters */
#define FLOOR_Y 330                     /* the ball's lowest point */
#define BALL_R 34
#define KEYS_Y 374
#define FACTS_Y 424

static const char logo[] = "FRANK AMIGA";

/* ---- the letters (frank-nes's drop) ---- */

static int bounce(int t) {
    if (t <= 0) return 0;
    if (t >= DROP) return 256;
    const int fall = DROP * 2 / 3;
    if (t < fall) return t * t * 256 / (fall * fall);
    const int u = t - fall, n = DROP - fall;
    return 256 - (u * (n - u) * 4 * 18) / (n * n);
}

static void draw_logo(int f) {
    ui_back_restore(LOGO_RECT);
    gfx_target(ui_back);
    gfx_clip(0, 0, 640, LOGO_Y + LOGO_H + 8);
    int x = GFX_W / 2 - topaz_width(logo, SCALE) / 2, k = 0;
    for (const char *p = logo; *p; p++, x += 8 * SCALE) {
        if (*p == ' ') continue;
        const int b = bounce(f - k * STAGGER);
        const int y = LOGO_Y - (256 - b) * 180 / 256;
        const char one[2] = {*p, 0};
        if (b > 0) topaz_draw(x, y, one, SCALE, 0, p >= logo + 6 ? pg_rows_orange : pg_rows_white, C_BLACK);
        k++;
    }
    gfx_noclip();
}

/* ---- the Boing ball ---- */

enum { B_RED = ART_BASE, B_WHITE, B_SHADOW };

static void ball_palette(void) {
    pal_set(B_RED, 0xDD1111U);
    pal_set(B_WHITE, 0xF4F4F4U);
    pal_set(B_SHADOW, 0x0B0C10U);
}

/* The ball at (cx, cy), turned by spin: its 8 x 8 checks on a tilted
 * sphere; the shadow on the floor under it */
static void draw_ball(int cx, int cy, float spin) {
    const float tilt = 0.35f, ct = cosf(tilt), st = sinf(tilt);
    gfx_fill(cx - BALL_R + 10, FLOOR_Y + BALL_R - 4, 2 * BALL_R - 4, 6, B_SHADOW);
    uint8_t *fb = ui_back;
    for (int y = -BALL_R; y <= BALL_R; y++) {
        const int py = cy + y;
        if (py < 0 || py >= GFX_H) continue;
        for (int x = -BALL_R; x <= BALL_R; x++) {
            const int d2 = x * x + y * y;
            if (d2 > BALL_R * BALL_R) continue;
            const float nx = x / (float)BALL_R, ny = y / (float)BALL_R;
            const float nz = sqrtf(1.0f - nx * nx - ny * ny);
            /* tilted about the view axis, then longitude and latitude */
            const float rx = nx * ct - ny * st, ry = nx * st + ny * ct;
            const float lon = atan2f(rx, nz) + spin, lat = asinf(ry);
            const int a = (int)floorf(lon * 8.0f / 3.14159265f), b = (int)floorf(lat * 8.0f / 3.14159265f);
            fb[py * GFX_W + cx + x] = ((a + b) & 1) ? B_WHITE : B_RED;
        }
    }
}

/* ---- the screen ---- */

static void facts(bool card) {
    char line[128];
    const char *disk = machine_hdf(0)[0] ? machine_hdf(0) : machine_disk(0);
    const char *b = strrchr(disk, '/');
    snprintf(line, sizeof line, "%s  \xC2\xB7  %s%s%s", machine_name(), machine_rom_name(), disk[0] ? "  \xC2\xB7  " : "",
             disk[0] ? (b ? b + 1 : disk) : "");
    text_level_max(12);
    text_draw_center(&font_bold, GFX_W / 2, FACTS_Y, line, RAMP_TEXT);
    text_level_max(15);
    snprintf(line, sizeof line, "v%s  \xC2\xB7  %s  \xC2\xB7  %s%s", FW_VERSION, FRANK_BOARD_ID, pg_clocks(),
             card ? "" : "  \xC2\xB7  no card");
    text_level_max(8);
    text_draw_center(&font_small, GFX_W / 2, FACTS_Y + 22, line, RAMP_TEXT);
    text_draw_center(&font_small, GFX_W / 2, FACTS_Y + 40, "\xC2\xA9 2026 Mikhail Matveev, https://rh1.tech", RAMP_TEXT);
    text_level_max(15);
    /* the keys */
    static const char *const keys[3][2] = {{"F11", "Files"}, {"F12", "Settings"}, {"Insert", "Help key"}};
    int w = 0;
    for (int i = 0; i < 3; i++)
        w += text_width(&font_bold, keys[i][0], -1) + 18 + 8 + text_width(&font_small, keys[i][1], -1) + (i < 2 ? 26 : 0);
    int x = GFX_W / 2 - w / 2;
    for (int i = 0; i < 3; i++) {
        x += ui_keycap(x, KEYS_Y, keys[i][0], false, RAMP_CARD, RAMP_ONCARD);
        x = text_draw(&font_small, x + 8, KEYS_Y + 18, keys[i][1], RAMP_MUTED) + 26;
    }
}

void welcome_show(bool card) {
    menu_screen_open();
    theme_load_palette();
    ball_palette();
    gfx_target(ui_bg);
    gfx_fill(0, 0, GFX_W, GFX_H, C_BG);
    facts(card);
    memcpy(ui_back, ui_bg, GFX_W * GFX_H);
    ui_show(0);
    ui_present();
    ui_input_flush();

    const int letters = 10, landed = (letters - 1) * STAGGER + DROP;
    float bx = 120, vx = 3.1f, by = FLOOR_Y - 80, vy = 0, spin = 0;
    int last_x = -1, last_y = 0;
    for (int f = 0; f < 300; f++) {
        if (f < 12) ui_show(ui_ease_io(f + 1, 12));
        if (ui_input(NULL)) break;
        const bool logo_dirty = f <= landed;
        if (logo_dirty) draw_logo(f);
        const int bar = f - landed;
        const bool bar_dirty = bar >= 0 && bar <= 20;
        if (bar_dirty) {
            gfx_target(ui_back);
            const int w = ui_ease(bar, 20, GFX_W / 2 - 24);
            gfx_fill(GFX_W / 2 - w, BAR_Y, 2 * w, 4, C_RED);
            if (bar >= 6) {
                text_level_max(1 + (bar - 6));
                gfx_fill(0, TAG_Y - 16, GFX_W, 24, C_BG);
                text_draw_center(&font_bold, GFX_W / 2, TAG_Y, "THE AMIGA EMULATOR FOR FRANK BOARDS", RAMP_MUTED);
                text_level_max(15);
            }
        }
        /* the ball: gravity, the floor, the walls */
        vy += 0.55f;
        by += vy;
        if (by > FLOOR_Y - BALL_R) by = FLOOR_Y - BALL_R, vy = -7.6f;
        bx += vx;
        if (bx > GFX_W - 40 - BALL_R || bx < 40 + BALL_R) vx = -vx;
        spin += vx > 0 ? 0.10f : -0.10f;
        const int x = (int)bx, y = (int)by;
        const int top = BAR_Y + 46;   /* the ball's room: under the tag line */
        gfx_target(ui_back);
        gfx_clip(0, top, GFX_W, FLOOR_Y + BALL_R + 4);
        if (last_x >= 0) ui_back_restore(last_x - BALL_R - 2, last_y - BALL_R - 2, 2 * BALL_R + 5, 2 * BALL_R + 5);
        ui_back_restore(0, FLOOR_Y + BALL_R - 4, GFX_W, 8);
        if (f > landed / 2) draw_ball(x, y, spin);
        gfx_noclip();
        int y0 = (last_x >= 0 && last_y < y ? last_y : y) - BALL_R - 2, y1 = (last_x >= 0 && last_y > y ? last_y : y) + BALL_R + 3;
        if (y0 < top) y0 = top;
        last_x = x, last_y = y;

        ui_hal_wait_vblank();
        if (logo_dirty) ui_copy_rect(LOGO_RECT);
        if (bar_dirty) ui_copy_rect(0, BAR_Y, 640, TAG_Y + 10 - BAR_Y);
        if (y1 > y0) ui_copy_rect(0, y0, 640, y1 - y0);
        ui_copy_rect(0, FLOOR_Y + BALL_R - 4, 640, 8);
    }
    ui_fade_out(12);
    menu_screen_close();
}

/* ---- the error screen ---- */

static bool err_open, err_card, err_aros;
static int err_sel;
static card_t err_c;

static const char *const err_btns[2] = {"Start AROS", "Retry"};

static void err_draw(void) {
    gfx_target(ui_back);
    memcpy(ui_back, ui_bg, GFX_W * GFX_H);
    const char *text = err_card
        ? "There is no Kickstart ROM in /amiga/kick/ on the card.\n"
          "Copy a 256 or 512 KB image there (any name) and the\n"
          "Amiga starts by itself. Encrypted ROMs (Amiga Forever's,\n"
          "with rom.key) cannot be used."
        : "There is no SD card, so there is no Kickstart.\n"
          "Insert a card (FAT32 or exFAT) with a Kickstart ROM\n"
          "in /amiga/kick/ and the Amiga starts by itself.";
    char buf[400];
    snprintf(buf, sizeof buf, "%s%s", text,
             err_aros ? "\n\nOr start AROS, the free Kickstart replacement\nbuilt into this firmware." : "");
    err_c = card_draw("No Kickstart", buf, err_aros ? err_btns : err_btns + 1, err_aros ? 2 : 1);
    card_buttons(&err_c, err_aros ? err_btns : err_btns + 1, err_aros ? 2 : 1, err_aros ? err_sel : 0);
    ui_hal_wait_vblank();
    ui_present();
}

int welcome_error(bool card, bool aros) {
    if (!err_open) {
        menu_screen_open();
        theme_load_palette();
        gfx_target(ui_bg);
        pg_draw_page();
        err_open = true;
        err_sel = aros ? 0 : 1;
        err_card = card, err_aros = aros;
        err_draw();
        ui_show(256);
        ui_input_flush();
    } else if (card != err_card || aros != err_aros) {
        err_card = card, err_aros = aros;
        err_draw();
    }
    if (!aros) err_sel = 1;
    const uint32_t t0 = ui_hal_ms();
    for (;;) {
        const uint32_t in = ui_input(NULL);
        if (in & (UI_BTN_LEFT | UI_BTN_RIGHT | UI_BTN_UP | UI_BTN_DOWN | UI_BTN_SELECT)) {
            if (aros) {
                err_sel ^= 1;
                card_buttons(&err_c, err_btns, 2, err_sel);
                card_show(&err_c);
            }
        }
        if (in & (UI_BTN_A | UI_BTN_START)) return err_sel == 0 ? WELCOME_START_AROS : WELCOME_RETRY;
        if (in & UI_BTN_B) return WELCOME_RETRY;
        if (ui_hal_ms() - t0 >= 1000) return WELCOME_RETRY;
        ui_hal_wait_vblank();
    }
}

void welcome_error_done(void) {
    if (!err_open) return;
    err_open = false;
    ui_fade_out(8);
    menu_screen_close();
}
