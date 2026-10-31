/*
 * frank-amiga — master: the menus' session (F12 settings, F11 files).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * After frank-dino's src/ui/menu.c. The menus are modal: the Amiga is
 * frozen (the slave stops between two instructions, media_pause()) and
 * the screen is theirs (ui/vga.c) until they close; then the Amiga runs
 * on and redraws its picture in full.
 *
 * Keys reach them as a byte stream with ANSI escape sequences for the
 * cursor keys, as frank-dino's do: the USB keyboard's HID usages are
 * turned into that here, and the console's `osdkey` feeds it too. While a
 * menu waits for a key, this loop keeps USB and the console going (the
 * main loop is inside it).
 */
#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "console.h"
#include "denise/denise.h"
#include "denise/denise_frames.h"
#include "media.h"
#include "osd.h"
#include "ui_browser.h"
#include "ui_nav.h"
#include "usb/usbhid.h"
#include "vga.h"

static bool open_;
static volatile int request;     /* MENU_NONE, MENU_SETTINGS, MENU_FILES */

bool menu_rescan_wanted;

bool menu_is_open(void) { return open_; }

void menu_request(int which) {
    if (!open_) request = which;
}

/* ── keys ────────────────────────────────────────────────────────────── */

#define KEYQ_SIZE 64

static volatile uint8_t keyq[KEYQ_SIZE];
static volatile uint8_t keyq_head, keyq_tail;

void menu_key(const char c) {
    const uint8_t h = keyq_head;
    if ((uint8_t)(h - keyq_tail) >= KEYQ_SIZE) return;   /* full; drop it */
    keyq[h % KEYQ_SIZE] = (uint8_t)c;
    keyq_head = (uint8_t)(h + 1);
}

static void keys(const char *s) {
    while (*s) menu_key(*s++);
}

/* HID usage -> ASCII, US layout, unshifted / shifted. */
static char hid_ascii(uint8_t hid, bool shift) {
    if (hid >= 0x04 && hid <= 0x1D) return (char)((shift ? 'A' : 'a') + hid - 0x04);
    if (hid >= 0x1E && hid <= 0x26) return (char)((shift ? "!@#$%^&*(" : "123456789")[hid - 0x1E]);
    switch (hid) {
    case 0x27: return shift ? ')' : '0';
    case 0x2C: return ' ';
    case 0x2D: return shift ? '_' : '-';
    case 0x2E: return shift ? '+' : '=';
    case 0x36: return shift ? '<' : ',';
    case 0x37: return shift ? '>' : '.';
    case 0x38: return shift ? '?' : '/';
    default:   return 0;
    }
}

/* One key press (HID usage) as the menus read keys. */
void menu_hid_key(uint8_t hid, bool shift) {
    switch (hid) {
    case 0x52: keys("\x1b[A"); return;       /* up */
    case 0x51: keys("\x1b[B"); return;       /* down */
    case 0x4F: keys("\x1b[C"); return;       /* right */
    case 0x50: keys("\x1b[D"); return;       /* left */
    case 0x4A: keys("\x1b[H"); return;       /* home */
    case 0x4D: keys("\x1b[F"); return;       /* end */
    case 0x4B: keys("\x1b[5~"); return;      /* page up */
    case 0x4E: keys("\x1b[6~"); return;      /* page down */
    case 0x28: case 0x58: menu_key('\r'); return;   /* Enter */
    case 0x29: menu_key(0x1b); return;       /* Esc */
    case 0x2A: menu_key(0x7f); return;       /* Backspace */
    case 0x2B: menu_key('\t'); return;       /* Tab */
    case 0x44: menu_key('\t'); return;       /* F11: files / close */
    case 0x45: menu_key('\\'); return;       /* F12: settings / close */
    case 0x3C: menu_key(0x06); return;       /* F3: find */
    default: {
        const char c = hid_ascii(hid, shift);
        if (c) menu_key(c);
    }
    }
}

/* The USB keyboard, read here while a menu is open (usb_amiga_poll() is
 * not running then). */
static void usb_keys(void) {
    usbhid_task();
    uint8_t code;
    int down;
    while (usbhid_get_key_action(&code, &down)) {
        if (!down) continue;
        usbhid_keyboard_state_t ks;
        usbhid_get_keyboard_state(&ks);
        menu_hid_key(code, (ks.modifier & 0x22u) != 0);   /* either shift */
    }
}

int menu_wait_key_timeout(const unsigned ms) {
    vga_ui_present();      /* what was drawn before waiting */
    const absolute_time_t deadline = make_timeout_time_ms(ms);
    for (;;) {
        usb_keys();
        console_service();
        if (keyq_tail != keyq_head) {
            const uint8_t k = keyq[keyq_tail % KEYQ_SIZE];
            keyq_tail = (uint8_t)(keyq_tail + 1);
            return k;
        }
        if (absolute_time_diff_us(get_absolute_time(), deadline) <= 0) return -1;
        sleep_ms(1);
    }
}

int menu_wait_key(void) {
    for (;;) {
        const int c = menu_wait_key_timeout(1000);
        if (c >= 0) return c;
    }
}

/* ── the session ─────────────────────────────────────────────────────── */

static void run(bool settings) {
    open_ = true;
    keyq_tail = keyq_head;                   /* nothing typed before counts */
    media_pause();
    /* The frame on screen becomes the menu's: first let core 1 render what
     * was queued (into the other) and a finished frame be swapped in. */
    for (int t = 0; t < 500; t++) {
        if (denise_ring_empty() && !dvi_display_frame_pending()) break;
        sleep_ms(1);
    }
    vga_set_mode(VGA_MODE_UI);
    if (settings) {
        ui_menu_run();
    } else {
        ui_browser_run();
    }
    vga_set_mode(VGA_MODE_AMIGA);
    media_resume();
    open_ = false;
}

/* The main loop: opens what was asked for. */
void menu_poll(void) {
    const int r = request;
    if (r == MENU_NONE || open_) return;
    request = MENU_NONE;
    run(r == MENU_SETTINGS);
}
