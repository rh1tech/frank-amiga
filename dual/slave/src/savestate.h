/*
 * frank-amiga — slave: savestates (the whole emulated machine, in PSRAM).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef FRANK_SAVESTATE_H
#define FRANK_SAVESTATE_H

#include <stdbool.h>
#include <stdint.h>

/* Core 1 (link op): ask core 0 to save (0) or load (1) slot `slot` at its
 * next frame end. */
void savestate_request(int load, int slot);
/* Core 0, once per emulated frame (after it is queued). */
void savestate_core0_frame(void);
/* A save or load waits for the next frame end. */
bool savestate_requested(void);
/* Core 1 (link ops): savestates through the master (link_proto.h STATE*).
 * Freeze at the next frame end; thaw (after the state was written back:
 * the display and drives start afresh). */
#include "amiga_link.h"
void savestate_freeze(void);
/* Core 0, while it waits for the CPU: freezes if one was asked for and the
 * CPU has stopped between instructions. */
void savestate_core0_poll(void);
void savestate_thaw(bool restored);
void savestate_info(link_state_info_t *info);
uint8_t *savestate_region(uint32_t region, uint32_t offset, uint32_t bytes);

#endif
