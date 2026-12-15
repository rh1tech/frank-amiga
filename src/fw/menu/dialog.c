/*
 * frank-amiga — the menus' requesters (ui_dialog.h) in frank-nes's look: a
 * card in the middle of the screen, its title in the accent, the text, and
 * its buttons as pills, the chosen one filled. Drawn over the screen in the
 * back layer; the caller repaints after, as with the old menus.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ui_dialog.h"

#include <stdio.h>
#include <string.h>

#include "page.h"

#define PAD 24
#define LH 21
#define BTN_H 30
#define MAX_W 560
#define MIN_W 320


/* The lines of `text` (split at '\n'), each wrapped into w: how many */
static int text_lines(const char *text, int w, int y, int x, bool draw) {
    int n = 0;
    char line[160];
    for (const char *p = text; p && *p;) {
        const char *nl = strchr(p, '\n');
        const int len = nl ? (int)(nl - p) : (int)strlen(p);
        snprintf(line, sizeof line, "%.*s", len, p);
        if (!line[0]) n++;
        else {
            /* centred line by line when it fits, wrapped otherwise */
            const int lw = text_width(&font_body, line, -1);
            if (lw <= w) {
                if (draw) text_draw(&font_body, x + (w - lw) / 2, y + n * LH, line, RAMP_ONCARD);
                n++;
            } else {
                n += text_draw_wrap(&font_body, x, y + n * LH, w, LH, 6, line, RAMP_ONCARD, draw);
            }
        }
        p = nl ? nl + 1 : NULL;
    }
    return n;
}

static int text_max_width(const char *text) {
    int best = 0;
    char line[160];
    for (const char *p = text; p && *p;) {
        const char *nl = strchr(p, '\n');
        const int len = nl ? (int)(nl - p) : (int)strlen(p);
        snprintf(line, sizeof line, "%.*s", len, p);
        const int w = text_width(&font_body, line, -1);
        if (w > best) best = w;
        p = nl ? nl + 1 : NULL;
    }
    return best;
}

static int btn_w(const char *label) {
    const int w = text_width(&font_bold, label, -1) + 36;
    return w < 96 ? 96 : w;
}

card_t card_draw(const char *title, const char *text, const char *const *btns, int n) {
    int bw = 0;
    for (int i = 0; i < n; i++) bw += btn_w(btns[i]) + (i ? 12 : 0);
    int tw = text_max_width(text);
    if (title) {
        const int t = text_width(&font_bold, title, -1);
        if (t > tw) tw = t;
    }
    card_t c;
    c.w = (tw > bw ? tw : bw) + 2 * PAD;
    if (c.w < MIN_W) c.w = MIN_W;
    if (c.w > MAX_W) c.w = MAX_W;
    const int lines = text_lines(text, c.w - 2 * PAD, 0, 0, false);
    /* PAD above the text (its first baseline 15 lower), PAD under the buttons */
    c.h = PAD + (title ? 34 : 0) + lines * LH - (LH - 15) + (n ? 20 + BTN_H : 0) + PAD;
    c.x = (GFX_W - c.w) / 2;
    c.y = (GFX_H - c.h) / 2;
    gfx_target(ui_back);
    gfx_shadow(c.x, c.y + 8, c.w, c.h, 12, 18, 12, RAMP_SHADOW);
    gfx_round_rect(c.x, c.y, c.w, c.h, 12, RAMP_CARD);
    gfx_round_frame(c.x, c.y, c.w, c.h, 12, RAMP_ACCENT);
    int y = c.y + PAD + 15;   /* the first baseline */
    if (title) {
        text_draw_center(&font_bold, GFX_W / 2, y, title, RAMP_ACCENT);
        y += 34;
    }
    text_lines(text, c.w - 2 * PAD, y, c.x + PAD, true);
    c.btn_y = c.y + c.h - PAD - BTN_H;
    return c;
}

void card_buttons(const card_t *c, const char *const *btns, int n, int sel) {
    int total = 0;
    for (int i = 0; i < n; i++) total += btn_w(btns[i]) + (i ? 12 : 0);
    int x = c->x + (c->w - total) / 2;
    gfx_target(ui_back);
    gfx_fill(c->x + 14, c->btn_y - 2, c->w - 28, BTN_H + 4, C_CARD);
    for (int i = 0; i < n; i++) {
        const int w = btn_w(btns[i]);
        if (i == sel) {
            gfx_round_rect(x, c->btn_y, w, BTN_H, BTN_H / 2, RAMP_SEL);
            text_draw_center(&font_bold, x + w / 2, c->btn_y + 20, btns[i], RAMP_ONSEL);
        } else {
            gfx_round_frame(x, c->btn_y, w, BTN_H, BTN_H / 2, RAMP_ONCARD);
            text_draw_center(&font_bold, x + w / 2, c->btn_y + 20, btns[i], RAMP_ONCARD);
        }
        x += w + 12;
    }
}

void card_show(const card_t *c) {
    ui_hal_wait_vblank();
    ui_copy_rect(c->x - 20, c->y - 12, c->w + 40, c->h + 40);
}

int ui_choice(const char *text, const char *const *btns, const int n, const int initial, const int esc_result) {
    card_t c = card_draw(NULL, text, btns, n);
    int sel = initial >= 0 && initial < n ? initial : 0;
    card_buttons(&c, btns, n, sel);
    card_show(&c);
    ui_input_flush();
    for (;;) {
        const uint32_t in = ui_input(NULL);
        if (!in) { ui_hal_wait_vblank(); continue; }
        if (in & (UI_BTN_LEFT | UI_BTN_UP)) sel = (sel + n - 1) % n;
        if (in & (UI_BTN_RIGHT | UI_BTN_DOWN | UI_BTN_SELECT)) sel = (sel + 1) % n;
        if (in & UI_BTN_A) return sel;
        if (in & (UI_BTN_B | UI_BTN_MENU)) return esc_result;
        card_buttons(&c, btns, n, sel);
        card_show(&c);
    }
}

bool ui_confirm(const char *text, const char *title, const bool default_yes) {
    static const char *const yn[2] = {"Yes", "No"};
    card_t c = card_draw(title, text, yn, 2);
    int sel = default_yes ? 0 : 1;
    card_buttons(&c, yn, 2, sel);
    card_show(&c);
    ui_input_flush();
    for (;;) {
        const uint32_t in = ui_input(NULL);
        if (!in) {
            const int ch = ui_hal_char();   /* Y and N answer at once */
            if (ch == 'y' || ch == 'Y') return true;
            if (ch == 'n' || ch == 'N') return false;
            ui_hal_wait_vblank();
            continue;
        }
        if (in & (UI_BTN_LEFT | UI_BTN_RIGHT | UI_BTN_UP | UI_BTN_DOWN | UI_BTN_SELECT)) sel ^= 1;
        if (in & UI_BTN_A) return sel == 0;
        if (in & (UI_BTN_B | UI_BTN_MENU)) return false;
        card_buttons(&c, yn, 2, sel);
        card_show(&c);
    }
}

void ui_toast(const char *msg, const bool warn, const int ms) {
    card_t c = card_draw(warn ? "frank-amiga" : NULL, msg, NULL, 0);
    card_show(&c);
    ui_input_flush();
    const uint32_t t0 = ui_hal_ms();
    for (;;) {
        if (ui_input(NULL)) return;
        if (ms > 0 && ui_hal_ms() - t0 >= (uint32_t)ms) return;
        ui_hal_wait_vblank();
    }
}
