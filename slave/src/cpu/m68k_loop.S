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
 *   m68ki_tracing = T1;
 *   a deferred interrupt is taken (m68k_set_irq_deferred());
 *   PPC = PC; IR = the word at PC from the 32-bit prefetch (pref_addr,
 *   pref_data: Copylock relies on it), PC += 2;
 *   the handler runs; its cycles are used (a 68000 register shift by an
 *   immediate count adds the count: bit 0 of the table entry);
 *   par_cpu_slot = par_cpu_base + ((par_cpu_odd + initial - remaining)
 *                  >> omegaCpuShift);
 *   the trace exception if T1 was set;
 * while cycles remain.
 */
#include "m68k_asm.h"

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
 *   r7  m68ki_opcode_blocks       r11 this instruction's cycles */
m68k_asm_run:
    push    {r4-r11, lr}
    sub     sp, sp, #4              @ 8-byte aligned stack for the calls
    ldr     r4, =m68ki_cpu
    ldr     r5, =m68ki_remaining_cycles
    /* SET_CYCLES(n); initial = n; USE_CYCLES(int_cycles); int_cycles = 0 */
    ldr     r2, =m68ki_initial_cycles
    str     r0, [r2]
    ldr     r1, [r4, #M68K_OFF_INT_CYCLES]
    subs    r0, r0, r1
    str     r0, [r5]
    movs    r1, #0
    str     r1, [r4, #M68K_OFF_INT_CYCLES]
    ldr     r6, =m68ki_opcode_block
    ldr     r7, =m68ki_opcode_blocks
    ldr     r8, =m68ki_handler_ptrs
    ldr     r9, =m68ki_handler_cycles
    ldr     r10, =chip_fetch_page
    movs    r1, #0
    str     r1, [sp]

    /* Sample the current Fast RAM code page once per CPU slice. */
    ldr     r0, [r4, #M68K_OFF_PC]
    lsrs    r1, r0, #16
    cmp     r1, #0x20
    blo     .Lpc_done
    cmp     r1, #0x40
    bhs     .Lpc_done
    subs    r1, r1, #0x20
    ldr     r2, =fast_ram_page_heat
    ldr     r3, [r2, r1, lsl #2]
    adds    r3, r3, #16
    str     r3, [r2, r1, lsl #2]
.Lpc_done:
.Lloop:
    /* m68ki_trace_t1() */
    ldr     r0, [r4, #M68K_OFF_T1_FLAG]
    ldr     r1, =m68ki_tracing
    str     r0, [r1]
    /* A deferred interrupt, at the instruction boundary */
    ldr     r1, =m68ki_irq_deferred
    ldr     r0, [r1]
    cmp     r0, #0
    bne     .Lirq
.Lirq_done:
    /* PPC = PC; the opcode from the prefetched long */
    ldr     r0, [r4, #M68K_OFF_PC]
    str     r0, [r4, #M68K_OFF_PPC]
    bic     r1, r0, #3
    ldr     r2, [r4, #M68K_OFF_PREF_ADDR]
    cmp     r1, r2
    bne     .Lprefetch
    ldr     r2, [r4, #M68K_OFF_PREF_DATA]
.Lhave_pref:
    tst     r0, #2
    ite     ne
    uxthne  r3, r2                  @ pc & 2: the low half
    lsreq   r3, r2, #16
    adds    r0, r0, #2
    str     r0, [r4, #M68K_OFF_PC]
    str     r3, [r4, #M68K_OFF_IR]
    /* index = opcode_blocks[opcode_block[ir >> 6]][ir & 63] */
    lsrs    r1, r3, #6
    ldrb    r1, [r6, r1]
    and     r2, r3, #63
    add     r1, r2, r1, lsl #6
    ldrh    r1, [r7, r1, lsl #1]
    ldrb    r11, [r9, r1]
    ldr     r2, [r8, r1, lsl #2]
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
    /* USE_CYCLES(cycles) */
    ldr     r0, [r5]
    subs    r0, r0, r11
    str     r0, [r5]
    /* Publish every four instructions; synchronized register accesses
     * publish their exact slot in parSync(). */
    ldr     r1, [sp]
    adds    r1, r1, #1
    str     r1, [sp]
    tst     r1, #3
    bne     .Lslot_done
    /* The CPU's slot for the chipset's core (parallel.h) */
    ldr     r1, =m68ki_initial_cycles
    ldr     r1, [r1]
    ldr     r2, =par_cpu_odd
    ldr     r2, [r2]
    add     r1, r1, r2
    subs    r1, r1, r0
    ldr     r2, =omegaCpuShift
    ldr     r2, [r2]
    lsrs    r1, r1, r2
    ldr     r2, =par_cpu_base
    ldr     r2, [r2]
    add     r1, r1, r2
    ldr     r2, =par_cpu_slot
    str     r1, [r2]
.Lslot_done:
    /* m68ki_exception_if_trace() */
    ldr     r1, =m68ki_tracing
    ldr     r1, [r1]
    cmp     r1, #0
    bne     .Ltrace
.Ltrace_done:
    ldr     r0, [r5]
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
    add     sp, sp, #4
    pop     {r4-r11, pc}

    /* Rare paths, out of the loop's way */
.Lirq:
    movs    r0, #0
    str     r0, [r1]
    bl      m68k_asm_check_interrupts
    b       .Lirq_done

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
    b       .Ltrace_done

    .ltorg
    .size m68k_asm_run, . - m68k_asm_run
