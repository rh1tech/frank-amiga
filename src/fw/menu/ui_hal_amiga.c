/*
 * frank-amiga — the menus' machine (ui_hal.h) on the board.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The menus draw 640x480 in 256 colours (frank-nes's) into the back layer
 * (ui_back, PSRAM). There is no room for such a screen in SRAM, so a line
 * is shown through the Amiga's own framebuffer: its rows in the interlace
 * format (AMIGA_ROW_LACE4), two output lines a row, 720 pixels and 16
 * colours each, which every scan-out (HSTX, PIO, VGA) already shows at full
 * resolution. A line's 16 are the colours it uses most; the rare others
 * (an anti-aliased edge of a second colour on a busy line) take the nearest
 * of them. The 640x480 sits in the middle of the picture (720x576: 40
 * pixels and 48 lines of page colour around it), cropped where the mode's
 * window is smaller.
 *
 * A palette change (a fade) only rewrites the rows' palettes, from the
 * palette entry behind each of a line's 16 slots (kept per output line).
 * The Amiga's picture comes back by itself when the emulation runs again:
 * Denise redraws every row.
 */
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/psram.h"

#include "amiga.h"
#include "fw_main.h"
#include "input.h"
#include "video.h"
#include "ui_core.h"

#define LINES (2 * AMIGA_FB_H)          /* output lines the framebuffer covers */

static uint16_t pal12[256];             /* the shown palette, as the rows' 0x0RGB */
static uint32_t pal_pending[256];
static bool pending;
static uint8_t (*slot_idx)[16];         /* LINES x the palette entry of each slot (PSRAM) */
static int line0;                       /* the output line of the screen's line 0 */
static int px0, cut, npx;               /* its pixel 0 in a row, columns cut off each side, shown */
static int ylo, yhi;                    /* the screen lines that are on the picture */

static inline uint16_t rgb12(uint32_t c) {
    return (uint16_t)(((c >> 12) & 0xF00) | ((c >> 8) & 0x0F0) | ((c >> 4) & 0x00F));
}

uint8_t *ui_hal_fb(void) { return ui_back; }

void *ui_hal_alloc(size_t n) { return frank_psram_malloc(n); }

uint32_t ui_hal_ms(void) { return to_ms_since_boot(get_absolute_time()); }

void ui_hal_audio(const int16_t *s, int n) { (void)s, (void)n; }

/* composite: text without edge levels, bolder (an edge reads as colour there) */
bool ui_hal_text_crisp(void) { return AMIGA_COMPOSITE; }

/* The colour shown for 0xRRGGBB: 4 bits a channel on every output */
uint32_t ui_hal_quantize(uint32_t c) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) out |= (uint32_t)(((c >> sh) & 255) >> 4) * 17u << sh;
    return out;
}

static void rows_palette(int l0, int l1) {
    amiga_row_t *fb = fw_framebuffer();
    for (int l = l0; l < l1; l++) {
        uint16_t *p = fb[l >> 1].pal + 16 * (l & 1);
        const uint8_t *s = slot_idx[l];
        for (int k = 0; k < 16; k++) p[k] = pal12[s[k]];
    }
}

void ui_hal_palette(const uint32_t *rgb) {
    memcpy(pal_pending, rgb, sizeof pal_pending);
    pending = true;
}

static void apply_palette(void) {
    if (!pending || !slot_idx) return;
    pending = false;
    for (int i = 0; i < 256; i++) pal12[i] = rgb12(pal_pending[i]);
    rows_palette(0, LINES);
}

void ui_hal_wait_vblank(void) {
    const uint32_t f = video_frames();
    do {
        fw_service();                   /* input, the console, the watchdog */
        tight_loop_contents();
    } while (video_frames() == f);
    apply_palette();
}

/* Where the screen goes in the mode's window (video_window()). */
static void place(void) {
    const video_window_t *w = video_window();
    const int lines = 2 * w->rows, cols = 2 * w->cols;
    if (lines >= UI_SCREEN_H) { line0 = 2 * w->row + (lines - UI_SCREEN_H) / 2; ylo = 0; yhi = UI_SCREEN_H; }
    else { line0 = 2 * w->row - (UI_SCREEN_H - lines) / 2; ylo = (UI_SCREEN_H - lines) / 2; yhi = ylo + lines; }
    if (cols >= UI_SCREEN_W) { px0 = 2 * w->col + (cols - UI_SCREEN_W) / 2; cut = 0; npx = UI_SCREEN_W; }
    else { px0 = 2 * w->col; cut = (UI_SCREEN_W - cols) / 2; npx = cols; }
}

/* Every row the page colour (slot 0 = C_BG) */
static void rows_blank(void) {
    amiga_row_t *fb = fw_framebuffer();
    for (int r = 0; r < AMIGA_FB_H; r++) {
        fb[r].mode = AMIGA_ROW_LACE4;
        fb[r].ncol[0] = fb[r].ncol[1] = 16;
        memset(fb[r].px.nib, 0, sizeof fb[r].px.nib);
    }
    for (int l = 0; l < LINES; l++) memset(slot_idx[l], C_BG, 16);
    rows_palette(0, LINES);
}

void ui_hal_open(void) {
    if (!slot_idx) slot_idx = frank_psram_malloc(LINES * 16);
    place();
    pending = false;
    for (int i = 0; i < 256; i++) pal12[i] = rgb12(pal_master[i]);
    rows_blank();
}

static inline uint32_t dist(uint32_t a, uint32_t b) {
    const int dr = (int)((a >> 16) & 255) - (int)((b >> 16) & 255);
    const int dg = (int)((a >> 8) & 255) - (int)((b >> 8) & 255);
    const int db = (int)(a & 255) - (int)(b & 255);
    return (uint32_t)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
}

/* One screen line into its output line: its 16 colours, the nibbles. */
static void show_line(int y) {
    static uint8_t src[UI_SCREEN_W];
    static uint16_t count[256];
    static uint8_t slot[256];
    const int l = line0 + y;
    if (l < 0 || l >= LINES) return;
    memcpy(src, ui_back + y * UI_SCREEN_W + cut, (size_t)npx);
    memset(count, 0, sizeof count);
    for (int x = 0; x < npx; x++) count[src[x]]++;
    /* the colours it has, the page's first (the border around the screen) */
    uint8_t idx[16], n = 1, used[256];
    int nused = 0;
    idx[0] = C_BG;
    for (int i = 0; i < 256; i++)
        if (count[i] && i != C_BG) used[nused++] = (uint8_t)i;
    if (nused > 15) {   /* the most used, by count */
        for (int i = 1; i < nused; i++) {
            const uint8_t v = used[i];
            int j = i;
            for (; j > 0 && count[used[j - 1]] < count[v]; j--) used[j] = used[j - 1];
            used[j] = v;
        }
    }
    for (int i = 0; i < nused && n < 16; i++) idx[n++] = used[i];
    for (int k = 0; k < n; k++) slot[idx[k]] = (uint8_t)k;
    for (int i = 15; i < nused; i++) {   /* the rest: the nearest of the 16 */
        const uint32_t c = pal_master[used[i]];
        uint32_t best = ~0u;
        for (int k = 0; k < n; k++) {
            const uint32_t d = dist(c, pal_master[idx[k]]);
            if (d < best) best = d, slot[used[i]] = (uint8_t)k;
        }
    }
    slot[C_BG] = 0;
    for (int k = n; k < 16; k++) idx[k] = C_BG;
    /* the nibbles: 720 pixels, the screen's from px0 */
    amiga_row_t *row = &fw_framebuffer()[l >> 1];
    uint8_t *nib = row->px.nib[l & 1];
    memset(nib, 0, AMIGA_FB_W);
    for (int x = 0; x < npx; x++) {
        const int p = px0 + x;
        const uint8_t s = slot[src[x]];
        if (p & 1) nib[p >> 1] |= s;
        else nib[p >> 1] |= (uint8_t)(s << 4);
    }
    memcpy(slot_idx[l], idx, 16);
    rows_palette(l, l + 1);
}

void ui_hal_show_lines(int y, int h) {
    if (!slot_idx) return;
    if (y < ylo) h -= ylo - y, y = ylo;
    if (y + h > yhi) h = yhi - y;
    for (int j = y; j < y + h; j++) show_line(j);
}

/* ---- buttons ---- */

#define KEY_UP 0x52
#define KEY_DOWN 0x51
#define KEY_LEFT 0x50
#define KEY_RIGHT 0x4F
#define KEY_ENTER 0x28
#define KEY_KP_ENTER 0x58
#define KEY_ESC 0x29
#define KEY_BACKSPACE 0x2A
#define KEY_TAB 0x2B
#define KEY_SPACE 0x2C
#define KEY_PGUP 0x4B
#define KEY_PGDN 0x4E
#define KEY_HOME 0x4A
#define KEY_END 0x4D
#define KEY_F11 0x44
#define KEY_F12 0x45

static int last_dev;                    /* 0 none yet, 1 a pad, 2 a keyboard */
static uint32_t presses;                /* buttons pressed since ui_hal_presses */
static uint8_t keyq[16];                /* keys pressed, for ui_hal_key_pressed / _char */
static uint8_t keyq_shift[16];
static unsigned keyq_n;

static uint32_t key_button(uint8_t k) {
    switch (k) {
    case KEY_UP: return UI_BTN_UP;
    case KEY_DOWN: return UI_BTN_DOWN;
    case KEY_LEFT: return UI_BTN_LEFT;
    case KEY_RIGHT: return UI_BTN_RIGHT;
    case KEY_ENTER: case KEY_KP_ENTER: return UI_BTN_A;
    case KEY_ESC: case KEY_BACKSPACE: return UI_BTN_B;
    case KEY_TAB: return UI_BTN_SELECT;
    case KEY_PGUP: return UI_BTN_L;
    case KEY_PGDN: return UI_BTN_R;
    case KEY_F12: case KEY_F11: return UI_BTN_MENU;
    }
    return 0;
}

/* The keys pressed since the last look (the console's too) */
static void drain_keys(void) {
    bool shift;
    int k;
    while ((k = input_ui_key(&shift)) >= 0) {
        last_dev = 2;
        presses |= key_button((uint8_t)k);
        if (keyq_n < sizeof keyq) keyq_shift[keyq_n] = shift, keyq[keyq_n++] = (uint8_t)k;
    }
}

bool ui_hal_kbd_hints(void) {
    if (last_dev) return last_dev == 2;
    return frank_input_keyboard() != FRANK_KBD_NONE || input_keyboard_mounted();
}

uint32_t ui_hal_buttons(void) {
    drain_keys();
    const uint32_t p = frank_input_pad(0) | frank_input_pad(1);
    uint32_t b = 0, k = 0;
    static const uint8_t keys[] = {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_KP_ENTER, KEY_ESC,
                                   KEY_BACKSPACE, KEY_TAB, KEY_PGUP, KEY_PGDN, KEY_F11, KEY_F12};
    for (unsigned i = 0; i < sizeof keys; i++)
        if (input_ui_held(keys[i])) k |= key_button(keys[i]);
    if (p & FRANK_PAD_UP) b |= UI_BTN_UP;
    if (p & FRANK_PAD_DOWN) b |= UI_BTN_DOWN;
    if (p & FRANK_PAD_LEFT) b |= UI_BTN_LEFT;
    if (p & FRANK_PAD_RIGHT) b |= UI_BTN_RIGHT;
    /* by position, as frank-nes: A is the right face button on a Nintendo pad */
    if (p & FRANK_PAD_EAST) b |= UI_BTN_A;
    if (p & FRANK_PAD_SOUTH) b |= UI_BTN_B;
    if (p & FRANK_PAD_START) b |= UI_BTN_START;
    if (p & FRANK_PAD_SELECT) b |= UI_BTN_SELECT;
    if (p & FRANK_PAD_L1) b |= UI_BTN_L;
    if (p & FRANK_PAD_R1) b |= UI_BTN_R;
    if ((p & (FRANK_PAD_SELECT | FRANK_PAD_START)) == (FRANK_PAD_SELECT | FRANK_PAD_START) || (p & FRANK_PAD_HOME))
        b |= UI_BTN_MENU;
    static uint32_t pads_was;
    if (p & ~pads_was) last_dev = 1;
    presses |= b & ~pads_was;
    pads_was = p;
    return b | k;
}

uint32_t ui_hal_presses(void) {
    drain_keys();
    const uint32_t r = presses;
    presses = 0;
    return r;
}

uint32_t ui_hal_pad_raw(int dev, int port) { (void)dev; return frank_input_pad(port < 0 ? 0 : port); }

bool ui_hal_key_held(uint8_t key) { return input_ui_held(key); }

static int keyq_take(bool *shift) {
    drain_keys();
    if (!keyq_n) return 0;
    const int k = keyq[0];
    if (shift) *shift = keyq_shift[0];
    keyq_n--;
    memmove(keyq, keyq + 1, keyq_n);
    memmove(keyq_shift, keyq_shift + 1, keyq_n);
    return k;
}

int ui_hal_key_pressed(void) { return keyq_take(NULL); }

int ui_hal_char(void) {
    bool shift = false;
    for (int k; (k = keyq_take(&shift)) != 0;) {
        if (k >= 0x04 && k <= 0x1D) return (shift ? 'A' : 'a') + (k - 0x04);
        if (k >= 0x1E && k <= 0x26) return '1' + (k - 0x1E);
        if (k == 0x27) return '0';
        if (k == KEY_SPACE) return ' ';
        if (k == 0x2D) return '-';
        if (k == 0x37) return '.';
    }
    return 0;
}

/* Forget the keys typed so far (a screen opens) */
void ui_hal_keys_flush(void) {
    drain_keys();
    keyq_n = 0;
    presses = 0;
}

