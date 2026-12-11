/*
 * frank-amiga — slave: checks for the assembly instruction loop.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stddef.h>
#include "../omega/m68kcpu.h"
#include "m68k_asm.h"

_Static_assert(offsetof(m68ki_cpu_core, ppc) == M68K_OFF_PPC, "M68K_OFF_PPC");
_Static_assert(offsetof(m68ki_cpu_core, pc) == M68K_OFF_PC, "M68K_OFF_PC");
_Static_assert(offsetof(m68ki_cpu_core, ir) == M68K_OFF_IR, "M68K_OFF_IR");
_Static_assert(offsetof(m68ki_cpu_core, t1_flag) == M68K_OFF_T1_FLAG, "M68K_OFF_T1_FLAG");
_Static_assert(offsetof(m68ki_cpu_core, int_cycles) == M68K_OFF_INT_CYCLES, "M68K_OFF_INT_CYCLES");
_Static_assert(offsetof(m68ki_cpu_core, stopped) == M68K_OFF_STOPPED, "M68K_OFF_STOPPED");
_Static_assert(offsetof(m68ki_cpu_core, pref_addr) == M68K_OFF_PREF_ADDR, "M68K_OFF_PREF_ADDR");
_Static_assert(offsetof(m68ki_cpu_core, pref_data) == M68K_OFF_PREF_DATA, "M68K_OFF_PREF_DATA");
_Static_assert(offsetof(m68ki_cpu_core, tracing) == M68K_OFF_TRACING, "M68K_OFF_TRACING");
_Static_assert(sizeof(m68ki_remaining_cycles) == 4 && sizeof(uint) == 4, "32-bit cycles");
