/*
 * frank-amiga — the menus' session (F12 settings, F11 files); each build
 * has its own (dual/master/src/ui/menu.c, src/fw/ui/menu.c).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MENU_NONE = 0, MENU_SETTINGS, MENU_FILES };

/* Ask for a menu (F12 / F11, the console); the main loop opens it. */
void menu_request(int which);
/* The main loop: runs a requested menu (modal; returns when it closes). */
void menu_poll(void);
bool menu_requested(void);   /* one is asked for and not open yet */
bool menu_is_open(void);

/* Keys into an open menu: bytes with ANSI cursor sequences, or HID usages. */
void menu_key(char c);
void menu_hid_key(uint8_t hid, bool shift);
int menu_wait_key(void);
int menu_wait_key_timeout(unsigned ms);

/* Set by a settings action that changed what the file browser lists. */
extern bool menu_rescan_wanted;

#ifdef __cplusplus
}
#endif
