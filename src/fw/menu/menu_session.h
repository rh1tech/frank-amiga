/*
 * frank-amiga — a menu screen on, and off again (menu.c): the Amiga stands
 * still meanwhile (main.c), the menus' layers and keys are set up, and at
 * the end the picture is the Amiga's again.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void menu_screen_open(void);
void menu_screen_close(void);

#ifdef __cplusplus
}
#endif
