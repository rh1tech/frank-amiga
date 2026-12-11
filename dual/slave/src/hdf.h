/*
 * frank-amiga — slave: the IDE drive's hard-disk image, from the master's
 * card (hdf.c).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef FRANK_HDF_H
#define FRANK_HDF_H

#include <stdbool.h>
#include <stdint.h>

void hdf_init(uint32_t image_sectors);   /* 0: no drive */
bool hdf_wanted(void);                   /* LINK_STREAM_WORDS_HDF */
/* HDFREQ's answer: 0 nothing, 1 block *arg wanted, 2 sector *arg written
 * (its data at *sector; hdf_sector_sent() once it went). */
uint32_t hdf_request(uint32_t *arg, const uint8_t **sector);
void hdf_sector_sent(void);
void hdf_block(uint32_t block, const uint8_t *data);   /* HDFDATA */
extern volatile uint32_t hdf_fetches, hdf_writes;

#endif
