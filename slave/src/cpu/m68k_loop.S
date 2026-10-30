/*
 * frank-amiga — slave: Musashi's instruction loop in Thumb-2 (Cortex-M33).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The loop of m68kcpu.c m68k_execute_running() (PICO_BUILD, FRANK_PARALLEL),
 * instruction for instruction the same, with what does not change during
 * a slice kept in registers. The C loop's own work was over a quarter of
 * the CPU's core under an A1200's 68EC020, its opcode fetch a fifth: the
 * handler index lookup, the cycle table, the prefetch's page lookup and
 * the CPU slot published after every instruction (parallel.h) reloaded
 * their tables and globals each time. Register-resident loop after
 * murmgenesis' m68k_core_opt.S.
 *
 * Per instruction, as the C loop:
 *   m68ki_tracing = T1 (in the CPU struct: m68kcpu.h);
 *   PPC = PC; IR = the word at PC from the 32-bit prefetch (pref_addr,
 *   pref_data: Copylock relies on it), PC += 2;
 *   the handler runs; its cycles are used (a 68000 register shift by an
 *   immediate count adds the count: bit 0 of the table entry);
 *   the trace exception if m68ki_tracing is set;
 * while cycles remain. Every PUBLISH_CYCLES or more (not per instruction:
 * the shared globals cost the loop a third of its time in Roots' precalc):
 *   par_cpu_slot = par_cpu_base + ((par_cpu_odd + initial - remaining)
 *                  >> omegaCpuShift) for the chipset's core (parallel.h),
 *   and a deferred interrupt's count goes down, taken at 0 (1:
 *   m68k_set_irq_deferred(), at this publish; 2: m68k_set_irq_late(), a
 *   raised level, at the next: a loop polling INTREQR sees the bit as on
 *   the hardware). m68k_execute() takes a count of 1 before the slice.
 */
#include "m68k_asm.h"

#define PUBLISH_CYCLES 16

    .syntax unified
    .cpu cortex-m33
    .thumb
    .section .time_critical.m68k_asm_run, "ax", %progbits

    .global m68k_asm_run
    .type m68k_asm_run, %function
    .thumb_func
/* int m68k_asm_run(int num_cycles)
 *   r4  &m68ki_cpu                r8  m68ki_handler_ptrs
 *   r5  &m68ki_remaining_cycles   r9  m68ki_handler_cycles
 *   r6  m68ki_opcode_block        r10 chip_fetch_page
 *   r7  m68ki_opcode_blocks       r11 this instruction's cycles
 * Stack: [sp] remaining cycles at or below which to publish next,
 *   [sp+4] par_cpu_odd, [sp+8] par_cpu_base, [sp+12] omegaCpuShift
 *   (fixed during a slice; the initial count is not: m68k_end_timeslice()
 *   lowers it when an instruction raises an interrupt, and a slot from the
 *   old one ran the chipset past the CPU, which then waited for it in
 *   parSync() forever). */
m68k_asm_run:
    push    {r4-r11, lr}
    sub     sp, sp, #20             @ 8-byte aligned stack for the calls
    ldr     r4, =m68ki_cpu
    ldr     r5, =m68ki_remaining_cycles
    ldr     r2, =m68ki_initial_cycles
    str     r0, [r2]
    ldr     r1, =par_cpu_odd
    ldr     r1, [r1]
    str     r1, [sp, #4]
    ldr     r1, =par_cpu_base
    ldr     r1, [r1]
    str     r1, [sp, #8]
    ldr     r1, =omegaCpuShift
    ldr     r1, [r1]
    str     r1, [sp, #12]
    /* SET_CYCLES(n); USE_CYCLES(int_cycles); int_cycles = 0 */
    ldr     r1, [r4, #M68K_OFF_INT_CYCLES]
    subs    r0, r0, r1
    str     r0, [r5]
    movs    r1, #0
    str     r1, [r4, #M68K_OFF_INT_CYCLES]
    subs    r0, r0, #PUBLISH_CYCLES
    str     r0, [sp]
    ldr     r6, =m68ki_opcode_block
    ldr     r7, =m68ki_opcode_blocks
    ldr     r8, =m68ki_handler_ptrs
    ldr     r9, =m68ki_handler_cycles
    ldr     r10, =chip_fetch_page

.Lloop:
    /* Loads issued ahead of their use: the M33 stalls an instruction that
     * uses a load's result right away, and the loop is mostly loads. */
    ldr     r0, [r4, #M68K_OFF_PC]
    ldr     r2, [r4, #M68K_OFF_PREF_ADDR]
    ldr     r3, [r4, #M68K_OFF_T1_FLAG]
    bic     r1, r0, #3
    /* PPC = PC; m68ki_trace_t1() */
    str     r0, [r4, #M68K_OFF_PPC]
    str     r3, [r4, #M68K_OFF_TRACING]
    /* the opcode from the prefetched long */
    cmp     r1, r2
    bne     .Lprefetch
    ldr     r2, [r4, #M68K_OFF_PREF_DATA]
.Lhave_pref:
    add     r1, r0, #2
    tst     r0, #2
    ite     ne
    uxthne  r3, r2                  @ pc & 2: the low half
    lsreq   r3, r2, #16
    str     r1, [r4, #M68K_OFF_PC]
    /* index = opcode_blocks[opcode_block[ir >> 6]][ir & 63] */
    lsrs    r1, r3, #6
    and     r2, r3, #63
    ldrb    r1, [r6, r1]
    str     r3, [r4, #M68K_OFF_IR]
    add     r1, r2, r1, lsl #6
    ldrh    r1, [r7, r1, lsl #1]
    ldr     r2, [r8, r1, lsl #2]
    ldrb    r11, [r9, r1]
    tst     r11, #1
    bne     .Lshift_cycles
.Lcycles_done:
#ifdef FRANK_PROF
    ldr     r0, =prof_c1_instr
    ldr     r1, [r0]
    adds    r1, r1, #1
    str     r1, [r0]
#endif
    blx     r2
    /* USE_CYCLES(cycles); m68ki_exception_if_trace() */
    ldr     r0, [r5]
    ldr     r1, [r4, #M68K_OFF_TRACING]
    ldr     r2, [sp]                @ the publish threshold
    subs    r0, r0, r11
    str     r0, [r5]
    cmp     r1, #0
    bne     .Ltrace
.Ltrace_done:
    /* r0 = remaining cycles, r2 = the threshold */
    cmp     r0, r2
    ble     .Lpublish
.Lpublish_done:
    cmp     r0, #0
    bgt     .Lloop

    /* PPC = PC; USE_CYCLES(int_cycles); int_cycles = 0; cycles run */
    ldr     r0, [r4, #M68K_OFF_PC]
    str     r0, [r4, #M68K_OFF_PPC]
    ldr     r1, [r4, #M68K_OFF_INT_CYCLES]
    ldr     r0, [r5]
    subs    r0, r0, r1
    str     r0, [r5]
    movs    r1, #0
    str     r1, [r4, #M68K_OFF_INT_CYCLES]
    ldr     r1, =m68ki_initial_cycles
    ldr     r1, [r1]
    subs    r0, r1, r0
    add     sp, sp, #20
    pop     {r4-r11, pc}

    /* Less frequent paths, out of the loop's way */
.Lpublish:
    /* The CPU's slot for the chipset's core; then a deferred interrupt */
    subs    r1, r0, #PUBLISH_CYCLES
    str     r1, [sp]
    ldr     r1, =m68ki_initial_cycles
    ldr     r1, [r1]
    ldr     r2, [sp, #4]
    add     r1, r1, r2
    subs    r1, r1, r0
    ldr     r2, [sp, #12]
    lsrs    r1, r1, r2
    ldr     r2, [sp, #8]
    add     r1, r1, r2
    ldr     r2, =par_cpu_slot
    str     r1, [r2]
    ldr     r1, =m68ki_irq_deferred
    ldr     r2, [r1]
    cmp     r2, #0
    beq     .Lpublish_done
    /* It counts publishes down (m68k_set_irq_late()): taken at 0 */
    subs    r2, r2, #1
    str     r2, [r1]
    bne     .Lpublish_done
    bl      m68k_asm_check_interrupts
    ldr     r0, [r5]
    b       .Lpublish_done

.Lshift_cycles:
    /* (cycles - 1) + 2 * the shift count (1..8) */
    lsrs    r0, r3, #9
    subs    r0, r0, #1
    and     r0, r0, #7
    adds    r0, r0, #1
    add     r11, r11, r0, lsl #1
    sub     r11, r11, #1
    b       .Lcycles_done

.Lprefetch:
    /* r0 = PC, r1 = PC & ~3: the long through the fetch page table
     * (chipFetchLongInline(); a 4-aligned long never straddles a page) */
    str     r1, [r4, #M68K_OFF_PREF_ADDR]
    ubfx    r2, r1, #16, #8         @ ADDRESS_68K(): 24 bits
    ldr     r2, [r10, r2, lsl #2]
    cbz     r2, .Lprefetch_slow
    uxth    r12, r1
    ldr     r2, [r2, r12]
    rev     r2, r2
    str     r2, [r4, #M68K_OFF_PREF_DATA]
    b       .Lhave_pref
.Lprefetch_slow:
    mov     r0, r1
    bl      m68k_asm_prefetch       @ sets pref_addr/pref_data, returns data
    mov     r2, r0
    ldr     r0, [r4, #M68K_OFF_PC]
    b       .Lhave_pref

.Ltrace:
    bl      m68k_asm_trace
    ldr     r0, [r5]
    ldr     r2, [sp]
    b       .Ltrace_done

    .ltorg
    .size m68k_asm_run, . - m68k_asm_run
