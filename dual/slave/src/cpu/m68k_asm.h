/*
 * frank-amiga — slave: the 68000/68EC020 instruction loop in Thumb-2
 * (m68k_loop.S), shared with C.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Offsets into Musashi's m68ki_cpu_core used by the assembly; m68k_asm.c
 * checks them against the C struct, so a layout change fails the build.
 */
#ifndef FRANK_M68K_ASM_H
#define FRANK_M68K_ASM_H

#define M68K_OFF_PPC        68
#define M68K_OFF_PC         72
#define M68K_OFF_IR        124
#define M68K_OFF_T1_FLAG   128
#define M68K_OFF_INT_CYCLES 172
#define M68K_OFF_STOPPED   176
#define M68K_OFF_PREF_ADDR 180
#define M68K_OFF_PREF_DATA 184
#define M68K_OFF_TRACING   188

#ifndef __ASSEMBLER__
/* Runs instructions for num_cycles CPU cycles (m68k_execute()'s loop);
 * returns the cycles run. */
int m68k_asm_run(int num_cycles);
/* C helpers the loop calls (m68kcpu.c): a deferred interrupt, the trace
 * exception, a prefetch the inline path cannot do. */
void m68k_asm_check_interrupts(void);
void m68k_asm_trace(void);
unsigned int m68k_asm_prefetch(unsigned int address);
#endif

#endif
