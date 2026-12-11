/*
 * frank-amiga — master: where the menu keeps its larger tables (PSRAM).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * frank-dino puts them in a .psram section; this firmware places its
 * PSRAM by hand (media.c, osd.c), so they get fixed addresses in the 64 KB
 * at 0x100000 that the old on-screen menu's file list used.
 */
#pragma once

#include "ui_model.h"

#define UI_PSRAM_BASE     (0x11000000u + 0x100000u)
#define UI_PSRAM_ENTRIES  ((void *)UI_PSRAM_BASE)                         /* browser, 40 KB */
#define UI_PSRAM_DYN      ((ui_dynrows_t *)(UI_PSRAM_BASE + 0xA000u))      /* dynamic rows */
