/*
 * frank-amiga (one chip) — the menus' session (F12 settings, F11 files):
 * frank-nes's menus (src/fw/menu/) over the Amiga's framebuffer.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The menus are modal: main.c stops calling amiga_run_frame() while one is
 * open, the screen is theirs (ui_hal_amiga.c) until it closes, then the
 * Amiga runs on and Denise redraws its picture.
 */
#include "menu.h"
#include "menu_session.h"

#include "pico/stdlib.h"

#include "amiga.h"
#include "fw_main.h"
#include "input.h"
#include "ui_browser.h"
#include "ui_core.h"
#include "ui_nav.h"
#include "video.h"

static bool open_, screen_on;
static volatile int request;     /* MENU_NONE, MENU_SETTINGS, MENU_FILES */

bool menu_rescan_wanted;

bool menu_is_open(void) { return open_; }
bool menu_requested(void) { return request != MENU_NONE && !open_; }

void menu_request(int which) {
    if (!open_) request = which;
}

void menu_screen_open(void) {
    if (screen_on) return;
    screen_on = true;
    sleep_ms(40);                  /* the Amiga's renderer (core 1) finishes what it had queued */
#if AMIGA_COMPOSITE
    video_composite_hires(true);   /* the menus' 640x480: the encoder's interlaced hires */
#endif
    ui_init();
    while (input_ui_key(NULL) >= 0) {}   /* the keys go to the menus; none typed before count */
    ui_hal_keys_flush();
    ui_hal_open();
}

void menu_screen_close(void) {
    if (!screen_on) return;
    screen_on = false;
    amiga_fb_fill(fw_framebuffer(), 0);   /* black until Denise draws the rows again */
#if AMIGA_COMPOSITE
    video_composite_hires(false);
#endif
    input_release_all();
}

/* The main loop: opens what was asked for. */
void menu_poll(void) {
    const int r = request;
    if (r == MENU_NONE || open_) return;
    request = MENU_NONE;
    open_ = true;
    menu_screen_open();
    if (r == MENU_SETTINGS) ui_menu_run();
    else ui_browser_run();
    menu_screen_close();
    open_ = false;
}
