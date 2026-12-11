// frank-amiga — native board pipeline: the few pico-sdk names the slave's
// host_link.c and the master's Denise files use, for a single-threaded
// desktop build (native/board_native.c).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifndef count_of
#define count_of(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define __not_in_flash_func(name) name
#define __not_in_flash(group)
static inline void __sev(void) {}
static inline void __wfe(void) {}
static inline void __dmb(void) {}
static inline unsigned get_core_num(void) { return 0; }
static inline void busy_wait_at_least_cycles(uint32_t c) { (void)c; }
typedef struct { volatile uint32_t timerawl; } native_timer_hw_t;
extern native_timer_hw_t native_timer_hw;
#define timer_hw (&native_timer_hw)
static inline void gpio_xor_mask64(uint64_t m) { (void)m; }
typedef unsigned int uint;
