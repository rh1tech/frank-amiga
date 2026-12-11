/*
 * frank-amiga, two chips — the link on this board's pins.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * frank-sdk's frank_link_init() pin logic (drivers/link/frank_link.c) for a
 * link_t of the firmware's own (its session and buffers are this firmware's):
 * bus A master -> slave, bus B back, either mirrored on FRANK Next rev B.
 */
#include "amiga_link.h"

#include "hardware/pio.h"

#ifndef FRANK_HAS_LINK
#error "frank-amiga dual: this board has no link (frank-sdk boards/*.yaml link)"
#endif
#ifndef FRANK_LINK_A_CLK
#define FRANK_LINK_A_CLK (FRANK_LINK_A_DATA + 8)
#endif
#ifndef FRANK_LINK_A_VALID
#define FRANK_LINK_A_VALID (FRANK_LINK_A_DATA + 9)
#endif
#ifndef FRANK_LINK_A_REVERSED
#define FRANK_LINK_A_REVERSED 0
#endif
#ifndef FRANK_LINK_B_CLK
#define FRANK_LINK_B_CLK (FRANK_LINK_B_DATA + 8)
#endif
#ifndef FRANK_LINK_B_VALID
#define FRANK_LINK_B_VALID (FRANK_LINK_B_DATA + 9)
#endif
#ifndef FRANK_LINK_B_REVERSED
#define FRANK_LINK_B_REVERSED 0
#endif

void amiga_link_init(link_t *l) {
    PIO pio = PIO_INSTANCE(FRANK_PIO_LINK);
#if FRANK_PIO0_GPIO_BASE || FRANK_PIO1_GPIO_BASE || FRANK_PIO2_GPIO_BASE
    if ((FRANK_PIO_LINK == 0 && FRANK_PIO0_GPIO_BASE) || (FRANK_PIO_LINK == 1 && FRANK_PIO1_GPIO_BASE) ||
        (FRANK_PIO_LINK == 2 && FRANK_PIO2_GPIO_BASE))
        pio_set_gpio_base(pio, 16);
#endif
    const link_bus_pins_t a = {FRANK_LINK_A_DATA, FRANK_LINK_A_CLK, FRANK_LINK_A_VALID, FRANK_LINK_A_REVERSED};
    const link_bus_pins_t b = {FRANK_LINK_B_DATA, FRANK_LINK_B_CLK, FRANK_LINK_B_VALID, FRANK_LINK_B_REVERSED};
#if FRANK_LINK_SIDE_MASTER
    const link_pins_t p = {a, b, FRANK_LINK_DB_OUT, FRANK_LINK_DB_IN, FRANK_LINK_FS, true};
#else
    const link_pins_t p = {b, a, FRANK_LINK_DB_OUT, FRANK_LINK_DB_IN, FRANK_LINK_FS, false};
#endif
    link_init_pins(l, pio, &p);
}
