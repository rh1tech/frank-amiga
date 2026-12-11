/*
 * frank-amiga — master: the file browser (F11), frank-dino's.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Modal: returns when it closes, true if the Amiga got something. */
bool ui_browser_run(void);
void ui_browser_rescan(void);
/* A Kickstart for the next boot (AROS takes aros-ext.bin along): ui_tree.c. */
void ui_set_kick(const char *path);

#ifdef __cplusplus
}
#endif
