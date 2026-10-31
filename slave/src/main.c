/*
 * frank-amiga — slave (RP2350A, U6): the Amiga's bus side.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Core 0 runs the emulator: 68000, Agnus (DMA slots, Copper, blitter),
 * CIAs, Paula's timing, disk DMA. Every display and audio event leaves
 * through the message ring (host_link.c). Core 1 is the link pump: it
 * streams the ring to the master and brings back input (link_pump.c).
 *
 * Console on UART1 (J4).
 */
#include <stdio.h>
#include <string.h>

#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "hardware/clocks.h"
#include "hardware/structs/scb.h"
#include "hardware/regs/addressmap.h"

#include "clocks.h"
#include "link_pins.h"
#include "psram_init.h"

#include "Memory.h"
#include "Host.h"
#include "HostRing.h"
#include "host_link.h"
#include "link_pump.h"
#include "upload.h"
#include "hdf.h"
#include "parallel.h"
#include "savestate.h"
extern volatile uint32_t host_dpf_rows;
#include "Collision.h"
#include "DisplayLayout.h"
#include "DisplayLayout.h"
#include "../omega/Chipset.h"
#include "../omega/CIA.h"
#include "../omega/CPU.h"
#include "../omega/DMA.h"
#include "../omega/Floppy.h"
#include "../omega/VideoStandard.h"
#include "m68k.h"

/* 68000 cycles per DMA slot (colour clock): 2 on a real A500. The CPU runs
 * in slices of OMEGA_CPU_SLICE_SLOTS slots (upstream main.c). */
#ifndef OMEGA_CPU_SLICE_SLOTS
#define OMEGA_CPU_SLICE_SLOTS 8
#endif
#define DMA_CPU_BATCH \
    (((200 + OMEGA_CPU_SLICE_SLOTS - 1) / OMEGA_CPU_SLICE_SLOTS) * \
     OMEGA_CPU_SLICE_SLOTS)

/* ── Hard faults: recorded in PSRAM (uncached) so they survive a reset ── */
#define FAULT_MAGIC 0xfa017badu
enum { FAULT_MAGIC_W, FAULT_PC, FAULT_LR, FAULT_CFSR, FAULT_HFSR,
       FAULT_MMFAR, FAULT_BFAR, FAULT_SP, FAULT_PSR, FAULT_R0, FAULT_R1,
       FAULT_R2, FAULT_R3, FAULT_R12, FAULT_CORE, FAULT_STACK,
       FAULT_STACK_WORDS = 24, FAULT_WORDS = FAULT_STACK + FAULT_STACK_WORDS };
static volatile uint32_t *fault_record(void) {
    return (volatile uint32_t *)(0x15000000u + BOARD_MAP_BOOT_STATE_OFFSET + 0x10u);
}

static void report_previous_fault(void) {
    volatile uint32_t *f = fault_record();
    if (f[FAULT_MAGIC_W] != FAULT_MAGIC) return;
    printf("Previous HARDFAULT: pc=%08lx lr=%08lx cfsr=%08lx hfsr=%08lx "
           "mmfar=%08lx bfar=%08lx sp=%08lx psr=%08lx\n",
           (unsigned long)f[FAULT_PC], (unsigned long)f[FAULT_LR],
           (unsigned long)f[FAULT_CFSR], (unsigned long)f[FAULT_HFSR],
           (unsigned long)f[FAULT_MMFAR], (unsigned long)f[FAULT_BFAR],
           (unsigned long)f[FAULT_SP], (unsigned long)f[FAULT_PSR]);
    printf("  core %lu r0=%08lx r1=%08lx r2=%08lx r3=%08lx r12=%08lx\n  stack:",
           (unsigned long)f[FAULT_CORE], (unsigned long)f[FAULT_R0],
           (unsigned long)f[FAULT_R1], (unsigned long)f[FAULT_R2],
           (unsigned long)f[FAULT_R3], (unsigned long)f[FAULT_R12]);
    for (int i = 0; i < FAULT_STACK_WORDS; i++)
        printf(" %08lx", (unsigned long)f[FAULT_STACK + i]);
    printf("\n");
    f[FAULT_MAGIC_W] = 0;
}

void __attribute__((noreturn, used)) hardfault_report(uint32_t *frame) {
    volatile uint32_t *f = fault_record();
    f[FAULT_PC] = frame[6];
    f[FAULT_LR] = frame[5];
    f[FAULT_CFSR] = scb_hw->cfsr;
    f[FAULT_HFSR] = scb_hw->hfsr;
    f[FAULT_MMFAR] = scb_hw->mmfar;
    f[FAULT_BFAR] = scb_hw->bfar;
    f[FAULT_SP] = (uint32_t)(uintptr_t)frame;
    f[FAULT_PSR] = frame[7];
    f[FAULT_R0] = frame[0]; f[FAULT_R1] = frame[1]; f[FAULT_R2] = frame[2];
    f[FAULT_R3] = frame[3]; f[FAULT_R12] = frame[4];
    f[FAULT_CORE] = get_core_num();
    for (int i = 0; i < FAULT_STACK_WORDS; i++)
        f[FAULT_STACK + i] = frame[8 + i];
    f[FAULT_MAGIC_W] = FAULT_MAGIC;
    printf("HARDFAULT: pc=%08lx lr=%08lx cfsr=%08lx hfsr=%08lx\n",
           (unsigned long)frame[6], (unsigned long)frame[5],
           (unsigned long)scb_hw->cfsr, (unsigned long)scb_hw->hfsr);
    for (;;) tight_loop_contents();
}

void __attribute__((naked)) isr_hardfault(void) {
    __asm volatile(
        "tst lr, #4\n"
        "ite eq\n"
        "mrseq r0, msp\n"
        "mrsne r0, psp\n"
        "b hardfault_report\n");
}

/* ── Input from the master, applied once per frame (upstream
 * src/usb_input.c usb_input_frame()) ── */
#define KEYQ 512u   /* typed text (console) arrives faster than a key a frame */
static uint8_t key_q[KEYQ];
static uint32_t key_head, key_tail;
static int mouse_dx, mouse_dy;
static uint8_t mouse_buttons;

static int clamp_delta(int d) { return d > 127 ? 127 : d < -127 ? -127 : d; }

/* Pacing: at most one emulated frame ahead of the master's display, so
 * emulation runs at exactly the refresh rate and Paula's 960 samples per
 * frame match the DAC's 48 kHz. If the master stops refreshing (not up
 * yet, being reflashed), run free rather than stall. */
static uint32_t pace_base;
static bool pace_locked;

static uint64_t pace_wait_us;           /* time core 0 waited: headroom */

/* The status line (every 2 s) goes out while core 0 waits for the display:
 * printf at 115200 baud held core 0 ~22 ms for a line, one late frame (a
 * hiccup) every report. Whatever is left at the next report is finished
 * there. */
static char status_line[400];
static uint32_t status_len, status_pos;

static void status_drain(void) {
    while (status_pos < status_len && uart_is_writable(uart_default))
        uart_putc_raw(uart_default, status_line[status_pos++]);
}

static void pace(void) {
    const uint32_t frames = host_frames_emulated;
    const uint64_t t0 = time_us_64();
    for (;;) {
        const uint64_t now = time_us_64();
        if (now - pump_refresh_us > 100000u) { pace_locked = false; return; }
        const uint32_t refreshes = pump_refreshes;
        if (!pace_locked) {             /* (re)lock: count from here */
            pace_locked = true;
            pace_base = frames - refreshes;
        }
        const int32_t ahead = (int32_t)(frames - (refreshes + pace_base));
        /* Behind (a heavy stretch): forget the deficit rather than sprint
         * to make it up, which would only produce audio faster than the
         * DAC plays it. */
        if (ahead < -2) pace_base = frames - refreshes;
        if (ahead <= 1) { pace_wait_us += time_us_64() - t0; return; }
        status_drain();
    }
}

/* Where chip RAM is in use this frame, for the SRAM bank promotion. */
static void sample_banks(void) {
    uint32_t a[24], w[24];
    int n = 0;
    /* The CPU's own pages: sampled per slice (Memory.c cpu_heat_sample()),
     * its stack here. */
    a[n] = m68k_get_reg(NULL, M68K_REG_SP); w[n++] = 64;
    /* frank-amiga: the chipset's reads weighted by what it read this frame
     * (a fetch a word or a 64-bit group, a Copper word), in the units of
     * the CPU's heat (Memory.c cpu_heat_sample()): with a few
     * per frame, an AGA screen's eight planes and a busy Copper never won
     * an SRAM bank from the CPU's Fast RAM, and the chipset's core stalled
     * on PSRAM (Roots: its slowest frames). Counted by page as fetched
     * (bitplane words, blits' words): the pointers at the frame's end left
     * a screen's upper page out (Castlevania's courtyard: page 9 cold, its
     * planes from PSRAM). */
    for (int i = 0; i < 32 && n < 18; ++i) {
        if (!dmaChipPageFetches[i]) continue;
        a[n] = (uint32_t)i << 16; w[n++] = dmaChipPageFetches[i];
        dmaChipPageFetches[i] = 0;
    }
    a[n] = chipset.cop1lc << 1; w[n++] = 2;
    /* Where the Copper executes now (a list jumped to, a per-line loop). */
    a[n] = (uint32_t)internal.copperPC << 1;
    w[n++] = dmaCopperFetches ? dmaCopperFetches : 1;
    dmaCopperFetches = 0;
    a[n] = chipset.bltdpt; w[n++] = 4;        /* a byte address */
    chip_bank_sample(a, w, n);
}

/* Kickstart's Alert (ROM 0xFC30A0..): the first one is recorded with its
 * number (D7) and the caller's stack, for the console. */
static volatile uint32_t alert_seen, alert_d7, alert_stack[8];
void frankTraceException(unsigned vector, unsigned pc) {
    pc &= 0xFFFFFFu;
    if (alert_seen || vector != 8 || pc < 0xFC3000u || pc >= 0xFC3100u) return;
    alert_d7 = m68k_get_reg(NULL, M68K_REG_D7);
    const uint32_t sp = m68k_get_reg(NULL, M68K_REG_SP);
    for (int i = 0; i < 8; i++) alert_stack[i] = m68k_read_memory_32(sp + 4u * (uint32_t)i);
    alert_seen = 1;
}

#ifdef FRANK_PC_RING
/* Debug: the last 256 instruction PCs, frozen when the CPU first enters
 * Kickstart 1.3's LED-flashing dead end (0xFC3000..). */
volatile uint32_t pc_ring[256], pc_ring_pos, pc_ring_frozen;
void __not_in_flash_func(frankPcRing)(unsigned pc) {
    if (pc_ring_frozen) return;
    pc &= 0xFFFFFFu;
    pc_ring[pc_ring_pos++ & 255u] = pc;
    if (pc >= 0xFC3000u && pc < 0xFC3100u) pc_ring_frozen = 1;
}

#endif

/* Joysticks (LINK_EV_JOY bits) by port. */
static uint8_t joy_bits[2];
static bool joy0_is_stick;

/* JOYxDAT of a joystick: right = bit 1, left = bit 9, bit 0 = down ^ right,
 * bit 8 = up ^ left. */
static uint16_t joy_word(uint8_t b) {
    const unsigned r = !!(b & LINK_JOY_RIGHT), l = !!(b & LINK_JOY_LEFT);
    const unsigned d = !!(b & LINK_JOY_DOWN), u = !!(b & LINK_JOY_UP);
    return (uint16_t)(r << 1 | (d ^ r) | l << 9 | (u ^ l) << 8);
}

/* The meter: core 0's wall time per frame, from the end of one pacing
 * wait to the start of the next, averaged over 25 frames. */
volatile uint32_t host_emu_tenths_ms;
/* The report's window: its longest frame and the frames over a display
 * period (each one costs emulated time, heard as the music slowing). */
static uint32_t frame_max_us, frames_late;
/* Core 0's cycles waiting for the CPU (core 1) this frame, and in the
 * window's slowest late frame: mostly waiting means the CPU's core held
 * the frame up, little means the chipset did. */
volatile uint32_t frame_wait_cyc;
static uint32_t late_frame_us, late_wait_cyc;

#ifdef FRANK_PROF
/* In PSRAM (the boot opcode table's area, unused once running): SRAM is
 * spoken for. SWD reads it there (0x11790000). */
#define PROF_RING 40u
#define prof_ring ((volatile uint32_t (*)[13])(0x11000000u + 0x790000u))
volatile uint32_t prof_ring_pos;
extern volatile uint32_t prof_c0_dma, prof_mfm_cyc_sum, prof_blit_cyc_sum;
#endif

static void emu_time_frame(bool after_pace) {
    static uint64_t t_start, sum_us;
    static uint32_t n;
    const uint64_t now = time_us_64();
    if (after_pace) { t_start = now; return; }
    if (!t_start) return;
    const uint32_t dt = (uint32_t)(now - t_start);
    const uint32_t wait_cyc = frame_wait_cyc;
    frame_wait_cyc = 0;
    /* Disk DMA's turbo (words a disk slot) follows core 0's load: a turbo
     * load streams up to a track a frame (several ms of this core), which
     * made the frames it fell in late (Arte's loads: 25-27 ms frames); it
     * backs off while frames are full and goes flat out while they are not. */
    {
        extern int turboFloppy;
        turboFloppy = dt < 14000u ? 8 : dt < 17000u ? 4 : 2;
    }
    if (dt > frame_max_us) frame_max_us = dt;
#ifdef FRANK_PROF
    {
        /* Per frame, for SWD (prof_ring_pos, prof_ring): its time, core 0's
         * wait for the CPU, and the running prof counters (reset with each
         * report: a frame across one is meaningless). */
        extern volatile uint32_t prof_c1_cpu, prof_c1_sync, prof_c1_lead, prof_c1_pump, prof_c1_instr;
        uint32_t *r = prof_ring[prof_ring_pos++ % PROF_RING];
        r[0] = dt; r[1] = wait_cyc; r[2] = prof_c0_dma; r[3] = prof_c1_cpu;
        r[4] = prof_c1_lead; r[5] = prof_c1_pump; r[6] = prof_c1_sync;
        r[7] = prof_c1_instr; r[8] = chip_bank_swaps; r[9] = host_evq_wait_us;
        r[10] = prof_mfm_cyc_sum; r[11] = prof_blit_cyc_sum; r[12] = chip_bank_swap_us_total;
    }
#endif
    if (dt > 20000u) {
        frames_late++;
        if (dt > late_frame_us) { late_frame_us = dt; late_wait_cyc = wait_cyc; }
    }
    sum_us += now - t_start;
    if (++n == 25u) {
        host_emu_tenths_ms = (uint32_t)((sum_us + 1250u) / 2500u);   /* 25 frames, 0.1 ms */
        sum_us = 0;
        n = 0;
    }
}

void host_frame_paced(void) {
    status_drain();     /* what the UART FIFO takes, each frame (no wait) */
    emu_time_frame(false);
    pace();
    emu_time_frame(true);
    sample_banks();
    upload_core0_frame();
#ifdef FRANK_PARALLEL
    /* A savestate is taken or restored with the CPU between instructions. */
    if (savestate_requested() && par_stop(true)) {
        savestate_core0_frame();
        par_resume();
    }
#else
    savestate_core0_frame();
#endif
    link_input_ev_t ev;
    while (pump_input_pop(&ev)) {
        switch (ev.type) {
        case LINK_EV_KEY:
            if (key_head - key_tail < KEYQ)
                key_q[key_head++ % KEYQ] = (uint8_t)((ev.a & 0x7F) | (ev.b ? 0x80 : 0));
            break;
        case LINK_EV_MOUSE:
            joy0_is_stick = false;
            mouse_dx += (int8_t)ev.a;
            mouse_dy += (int8_t)ev.b;
            mouse_buttons = ev.c;
            break;
        case LINK_EV_JOY:
            if (ev.a < 2) {
                joy_bits[ev.a] = ev.b;
                if (ev.a == 0) joy0_is_stick = true;
            }
            break;
        case LINK_EV_RESET:
            hostResetRequested = 1;
            break;
        case LINK_EV_FLOPPY:
            floppyRealSpeed = ev.a != 0;
            break;
        default:
            break;
        }
    }
    const int dx = clamp_delta(mouse_dx), dy = clamp_delta(mouse_dy);
    mouse_dx -= dx;
    mouse_dy -= dy;
    /* JOY0DAT: vertical counter in the high byte, horizontal in the low
     * (a mouse), or a joystick's directions once port 0 has one. */
    if (joy0_is_stick) {
        chipset.joy0dat = joy_word(joy_bits[0]);
    } else {
        const uint8_t h = (uint8_t)((chipset.joy0dat & 0xFF) + dx);
        const uint8_t v = (uint8_t)((chipset.joy0dat >> 8) + dy);
        chipset.joy0dat = (uint16_t)(v << 8 | h);
    }
    chipset.joy1dat = joy_word(joy_bits[1]);
    const bool fire0 = (mouse_buttons & 1) || (joy_bits[0] & LINK_JOY_FIRE);
    const bool fire1 = joy_bits[1] & LINK_JOY_FIRE;
    if (fire0) CIAA.pra &= (uint8_t)~0x40; else CIAA.pra |= 0x40;
    if (fire1) CIAA.pra &= (uint8_t)~0x80; else CIAA.pra |= 0x80;
    /* Second buttons: POTGOR DATLY (port 0) / DATRY (port 1); third: DATLX. */
    if ((mouse_buttons & 2) || (joy_bits[0] & LINK_JOY_FIRE2)) chipset.potinp &= (uint16_t)~0x0400; else chipset.potinp |= 0x0400;
    if (mouse_buttons & 4) chipset.potinp &= (uint16_t)~0x0100; else chipset.potinp |= 0x0100;
    if (joy_bits[1] & LINK_JOY_FIRE2) chipset.potinp &= (uint16_t)~0x4000; else chipset.potinp |= 0x4000;
    /* One key per frame: the keyboard's serial handshake cannot take more. */
    if (key_tail != key_head) {
        const uint8_t e = key_q[key_tail++ % KEYQ];
        hostAmigaKey(e & 0x7F, e & 0x80);
    }
}

/* ── Emulation loop (upstream main.c) ── */
#ifdef FRANK_PROF
volatile uint32_t prof_c0_dma, prof_c0_wait_cpu;
volatile uint32_t prof_mfm_cyc_max, prof_mfm_count, prof_mfm_cyc_sum;   /* Floppy.c track encodes */
volatile uint32_t prof_blit_cyc_max, prof_blit_count, prof_blit_cyc_sum; /* DMA.c computed blits */
#endif

#define DWT_CYCCNT (*(volatile uint32_t *)0xE0001004u)

static void __not_in_flash_func(emulation_loop)(void) {
    static int cpu_cycle_balance;
    *(volatile uint32_t *)0xE000EDFCu |= 1u << 24;   /* DEMCR.TRCENA */
    *(volatile uint32_t *)0xE0001000u |= 1u;         /* DWT CYCCNTENA */
#ifdef FRANK_PROF
    prof_dwt_on();
#endif
    uint64_t next_report = time_us_64() + 2000000u;
    uint32_t last_frames = 0;
    for (;;) {
#ifdef FRANK_SLICE_FIXED
        for (int i = 0; i < DMA_CPU_BATCH; i += OMEGA_CPU_SLICE_SLOTS) {
            dma_run(OMEGA_CPU_SLICE_SLOTS);
            cpu_cycle_balance += OMEGA_CPU_CYCLES_PER_SLOT * OMEGA_CPU_SLICE_SLOTS;
            if (cpu_cycle_balance > 0)
                cpu_cycle_balance -= m68k_execute(cpu_cycle_balance);
        }
#elif defined(FRANK_PARALLEL)
        /* The chipset behind the CPU on core 1 (parallel.h). */
        for (int i = 0; i < 64; i++) {
            const uint32_t target = par_cpu_slot;
            __dmb();
            uint32_t n = target - par_dma_slot;
            /* frank-amiga: runs of a few slots cost more in the loop's own
             * work (blitter and beam snapshot, colour queue) than in the
             * slots: wait for PAR_MIN_RUN unless the CPU waits for us. */
            if (n < PAR_MIN_RUN && !par_cpu_parked && !par_stop_req)
                n = 0;
            if (!n) {
                /* Colour writes due at this slot (the CPU may wait for
                 * them, parSync()). */
#ifdef FRANK_COLOUR_DEFER
                par_colour_apply(par_dma_slot, 0);
#endif
                /* Waiting for the CPU: build messages meanwhile. */
                const uint32_t c0 = DWT_CYCCNT;
                savestate_core0_poll();
                upload_core0_hold();
                host_events_drain_batch(16);
#ifdef FRANK_PROF
                prof_c0_wait_cpu += DWT_CYCCNT - c0;
#endif
                frame_wait_cyc += DWT_CYCCNT - c0;
                continue;
            }
            if (n > 227u)
                n = 227u;
#ifdef FRANK_COLOUR_DEFER
            n = par_colour_apply(par_dma_slot, n);
#endif
#ifdef FRANK_PROF
            const uint32_t c0 = PROF_CYC;
            dma_run((int)n);
            prof_c0_dma += PROF_CYC - c0;
#else
            dma_run((int)n);
#endif
            par_publish_blit(par_dma_slot + n);
            __dmb();
            par_dma_slot += n;
        }
        (void)cpu_cycle_balance;
#else
        /* CPU first, chipset caught up at its register accesses (DMA.c). */
        for (int i = 0; i < DMA_CPU_BATCH; )
            i += dmaRunSlice(&cpu_cycle_balance);
#endif
#ifdef FRANK_PARALLEL
        if (hostResetRequested && par_stop(true)) {
            hostResetRequested = 0;
            cpu_keyboard_reset();
            par_resume();
        }
#else
        if (hostResetRequested) {
            hostResetRequested = 0;
            cpu_keyboard_reset();
        }
#endif
        const uint64_t now = time_us_64();
        if (now >= next_report) {
            const uint32_t f = host_frames_emulated;
            static uint64_t last_wait;
            static uint32_t last_evq_wait;
            const uint32_t busy = 100u - (uint32_t)((pace_wait_us - last_wait) * 100u / (now - next_report + 2000000u));
            last_wait = pace_wait_us;
            const uint32_t late_wait_us = late_wait_cyc / (clock_get_hz(clk_sys) / 1000000u);
            /* frank-amiga: a line not out yet is dropped, never waited for
             * (finishing it here held core 0 up to ~17 ms every report:
             * a hitch every 2 s, Castlevania's title and courtyard). */
            const int len = snprintf(status_line, sizeof status_line,
                   "emu: %.1f frames/s, busy %lu%%, max %lu.%lu ms, late %lu (cpu wait %lu.%lu of %lu.%lu ms), link %lu req %lu chunks %lu kwords "
                   "%lu resyncs, audio drops %lu, bank swaps %lu (max %lu us), evq wait %lu us, bplcon0 %04x, dpf rows %lu, clx %d, line0 %d, pc %06lx\r\n",
                   (double)(f - last_frames) * 1e6 / (double)(now - next_report + 2000000u),
                   (unsigned long)busy, (unsigned long)(frame_max_us / 1000u),
                   (unsigned long)(frame_max_us / 100u % 10u), (unsigned long)frames_late,
                   (unsigned long)(late_wait_us / 1000u), (unsigned long)(late_wait_us / 100u % 10u),
                   (unsigned long)(late_frame_us / 1000u), (unsigned long)(late_frame_us / 100u % 10u),
                   (unsigned long)pump_requests, (unsigned long)pump_chunks,
                   (unsigned long)(pump_words / 1000u), (unsigned long)pump_resyncs,
                   (unsigned long)hostAudioDrops, (unsigned long)chip_bank_swaps,
                   (unsigned long)chip_bank_swap_us_max, (unsigned long)(host_evq_wait_us - last_evq_wait),
                   chipset.bplcon0, (unsigned long)host_dpf_rows, clxActive != 0, omegaDirectFirstLine, (unsigned long)m68k_get_reg(NULL, M68K_REG_PC));
            status_len = len > 0 ? (uint32_t)(len < (int)sizeof status_line ? len : (int)sizeof status_line - 1) : 0u;
            status_pos = 0;
            next_report = now + 2000000u;
            frame_max_us = 0;
            chip_bank_swap_us_max = 0;
            last_evq_wait = host_evq_wait_us;
            frames_late = 0;
            late_frame_us = late_wait_cyc = 0;
            if (alert_seen == 1) {
                alert_seen = 2;
                printf("ALERT %08lx, stack %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n",
                       (unsigned long)alert_d7, (unsigned long)alert_stack[0], (unsigned long)alert_stack[1],
                       (unsigned long)alert_stack[2], (unsigned long)alert_stack[3], (unsigned long)alert_stack[4],
                       (unsigned long)alert_stack[5], (unsigned long)alert_stack[6], (unsigned long)alert_stack[7]);
            }
#ifdef DMA_SLOT_STATS
            extern uint32_t dma_stat_slow, dma_stat_batched, dma_stat_skipped, dma_stat_cop, dma_stat_blit;
            printf("slots/frame: slow %lu (copper %lu, blitter %lu) batched %lu skipped %lu\n",
                   (unsigned long)(dma_stat_slow / (f - last_frames + 1)),
                   (unsigned long)(dma_stat_cop / (f - last_frames + 1)),
                   (unsigned long)(dma_stat_blit / (f - last_frames + 1)),
                   (unsigned long)(dma_stat_batched / (f - last_frames + 1)),
                   (unsigned long)(dma_stat_skipped / (f - last_frames + 1)));
            dma_stat_slow = dma_stat_batched = dma_stat_skipped = dma_stat_cop = dma_stat_blit = 0;
            {
                /* Syncs a frame by register (pairs: word offset & ~1), the busiest. */
                extern uint16_t par_sync_count[2][128];
                printf("syncs/frame:");
                for (int k = 0; k < 10; ++k) {
                    int bw = 0, bi = 0; uint32_t bv = 0;
                    for (int w = 0; w < 2; ++w)
                        for (int i = 0; i < 128; ++i)
                            if (par_sync_count[w][i] > bv) { bv = par_sync_count[w][i]; bw = w; bi = i; }
                    if (!bv) break;
                    printf(" %c%03x:%lu", bw ? 'W' : 'R', bi * 4, (unsigned long)(bv / (f - last_frames + 1)));
                    par_sync_count[bw][bi] = 0;
                }
                printf("\n");
                memset(par_sync_count, 0, sizeof par_sync_count);
            }
            {
                extern uint32_t dma_cyc_slots, dma_cyc_copper, dma_cyc_colour, dma_cyc_blit, dma_cyc_cpu, dma_cyc_dma, dma_cyc_wait, dma_cyc_eol, dma_cyc_p1;
                static int dwt_on;
                if (!dwt_on) {   /* DEMCR.TRCENA, DWT_CTRL.CYCCNTENA */
                    *(volatile uint32_t *)0xE000EDFCu |= 1u << 24;
                    *(volatile uint32_t *)0xE0001000u |= 1u;
                    dwt_on = 1;
                }
                const uint32_t fr = f - last_frames + 1;
                printf("kcycles/frame: cpu %lu (incl. catch-ups), dma %lu, slot calls %lu (copper %lu, colour writes %lu, blitter %lu)\n",
                       (unsigned long)(dma_cyc_cpu / fr / 1000u), (unsigned long)(dma_cyc_dma / fr / 1000u),
                       (unsigned long)(dma_cyc_slots / fr / 1000u), (unsigned long)(dma_cyc_copper / fr / 1000u),
                       (unsigned long)(dma_cyc_colour / fr / 1000u), (unsigned long)(dma_cyc_blit / fr / 1000u));
                printf("kcycles/frame: ring wait %lu, end of line %lu, plane-1 blocks (copper runs) %lu\n",
                       (unsigned long)(dma_cyc_wait / fr / 1000u), (unsigned long)(dma_cyc_eol / fr / 1000u),
                       (unsigned long)(dma_cyc_p1 / fr / 1000u));
                dma_cyc_slots = dma_cyc_copper = dma_cyc_colour = dma_cyc_blit = dma_cyc_cpu = dma_cyc_dma = 0;
                dma_cyc_wait = dma_cyc_eol = dma_cyc_p1 = 0;
            }
#endif
#ifdef FRANK_PROF
            {
                const uint32_t fr = f - last_frames ? f - last_frames : 1u;
                static uint32_t evq_w0, evq_u0;
                extern volatile uint32_t prof_c1_instr;
                printf("prof mfm tracks %lu max %lu us; ", (unsigned long)prof_mfm_count,
                       (unsigned long)(prof_mfm_cyc_max / 504u));
                prof_mfm_count = prof_mfm_cyc_max = 0;
                printf("blits %lu max %lu us; ", (unsigned long)prof_blit_count,
                       (unsigned long)(prof_blit_cyc_max / 504u));
                prof_blit_count = prof_blit_cyc_max = 0;
                printf("prof 68k instr/frame %lu; ", (unsigned long)(prof_c1_instr / fr));
                prof_c1_instr = 0;
                printf("prof evq waits %lu (%lu us)/frame; kcyc/frame: c0 dma %lu wait-cpu %lu | c1 cpu %lu (sync waits %lu, %lu syncs) lead-wait %lu pump %lu\n",
                       (unsigned long)((host_evq_waits - evq_w0) / fr), (unsigned long)((host_evq_wait_us - evq_u0) / fr),
                       (unsigned long)(prof_c0_dma / fr / 1000u), (unsigned long)(prof_c0_wait_cpu / fr / 1000u),
                       (unsigned long)(prof_c1_cpu / fr / 1000u), (unsigned long)(prof_c1_sync / fr / 1000u),
                       (unsigned long)(prof_c1_syncs / fr), (unsigned long)(prof_c1_lead / fr / 1000u),
                       (unsigned long)(prof_c1_pump / fr / 1000u));
#ifdef FRANK_BEAM_CHECK
                {
                    extern volatile uint32_t beam_fast, beam_bad, beam_bad_last;
                    printf("beam fast %lu bad %lu last %08lx\n", (unsigned long)beam_fast,
                           (unsigned long)beam_bad, (unsigned long)beam_bad_last);
                }
#endif
                evq_w0 = host_evq_waits;
                evq_u0 = host_evq_wait_us;
                prof_c0_dma = prof_c0_wait_cpu = 0;
                prof_c1_cpu = prof_c1_sync = prof_c1_syncs = prof_c1_lead = prof_c1_pump = 0;
            }
#endif
            last_frames = f;
#ifdef CHIP_BANK_PROFILE
            printf("banks:");
            for (uint32_t b = 0; b < CHIP_BANKS; b++) {
                printf(" %lu", (unsigned long)(chip_bank_hits[b] / 1000u));
                chip_bank_hits[b] = 0;
            }
            printf("\n");
#endif
        }
    }
}

int main(void) {
    const bool clk_ok = frank_clocks_init();
    stdio_init_all();
    printf("\n\nfrank-amiga slave (%s %s)\n", __DATE__, __TIME__);
    if (!clk_ok) printf("WARNING: clock setup failed\n");
    frank_clocks_report();

    psram_init_with_freq(S_PSRAM_CS_PIN, FRANK_PSRAM_MAX_MHZ);
    report_previous_fault();
    
    {   /* The machine's RAM, as the master booted us (an A500's by default). */
        const uint32_t bf = upload_boot_flags();
        static const uint32_t chip[4] = { 0x80000u, 0x100000u, 0x200000u, 0x80000u };
        static const uint32_t slow[4] = { 0x80000u, 0u, 0x100000u, 0x80000u };
        memory_configure(chip[(bf >> LINK_BOOT_CHIP_SHIFT) & 3u],
                         slow[(bf >> LINK_BOOT_SLOW_SHIFT) & 3u]);
        /* The video standard, before anything reads it. */
        omegaVideoNtsc = (bf & LINK_BOOT_NTSC) != 0;
        floppyRealSpeed = (bf & LINK_BOOT_FLOPPY_REAL) != 0;
        /* The machine: an A1200 (AGA, 68EC020 at 14 MHz) or an A500. */
        omegaAga = (bf & LINK_BOOT_A1200) != 0;
        hdf_init(upload_hdf_sectors());   /* the IDE drive, if the master has an image */
        omegaCpuShift = omegaAga ? 2 : 1;
        dmaVideoStandardInit((bf & LINK_BOOT_ROWS256) ? 256 : 240);
        printf("Video: %s (%d lines)\n", OMEGA_VIDEO_NAME, OMEGA_VIDEO_FRAME_LINES);
    }
    memory_init();
    multicore_launch_core1(pump_core1_entry);

    /* The machine's ROM, extended ROM and DF0 come from the master (it
     * uploads them from its microSD and reboots us with LINK_OP_BOOT). With
     * no upload, wait for the master a while, then fall back to images
     * written to our own flash (bench development). */
    uint32_t rom_size = 0;
    const uint8_t *rom = upload_rom(&rom_size);
    for (int i = 0; !rom && i < 40; i++) {
        sleep_ms(100);                  /* the master may upload and BOOT */
    }
    const uint8_t *ext = NULL, *adf = NULL, *adf1 = NULL;
    uint32_t rom_flags = 0;
    bool df1_on = false;
    if (rom) {
        ext = upload_ext_rom();
        const uint32_t flags = upload_boot_flags();
        rom_flags = flags;
        if (flags & LINK_BOOT_DF0_DISK) adf = upload_df(0);
        if (flags & LINK_BOOT_DF1_DISK) adf1 = upload_df(1);
        df1_on = (flags & LINK_BOOT_DF1) != 0;
        printf("ROM: uploaded by the master (%lu KB)%s%s%s\n", (unsigned long)(rom_size / 1024u),
               ext ? ", extended ROM" : "", adf ? ", DF0 disk" : "",
               adf1 ? ", DF1 disk" : df1_on ? ", DF1 empty" : "");
    } else {
        rom = (const uint8_t *)BOARD_ROM_FLASH_BASE;
        rom_size = BOARD_ROM_SIZE;
        if (((const uint8_t *)BOARD_EXT_ROM_FLASH_BASE)[0] == 0x11)
            ext = (const uint8_t *)BOARD_EXT_ROM_FLASH_BASE;
        if (*(const uint32_t *)BOARD_ADF_FLASH_BASE != 0xFFFFFFFFu)
            adf = (const uint8_t *)BOARD_ADF_FLASH_BASE;
        printf("ROM: nothing uploaded, using flash images\n");
    }
    if (!memory_set_rom(rom, rom_size))
        printf("ROM: not a Kickstart image\n");
    if (ext) memory_set_ext_rom(ext);

    hostInit();
    cpu_select_68020(omegaAga);    /* the A1200's 68EC020 */
    cpu_init();
    ChipsetInit();
    for (int drive = 0; drive < 4; ++drive)
        floppyInit(drive);
    /* DF0: the disk if there is one. Otherwise an empty drive: every track
     * reads as a sync word and nothing else, so trackdisk times out and
     * Kickstart shows its insert-disk screen. */
    if (rom_flags & LINK_BOOT_DF0_EXT) {
        floppyMountExternal(0);
        df[0].hasDisk = 1;
        df[0].pra &= 0xFB;
        printf("DF0: flux image\n");
    } else if (adf && floppyMountADF(0, adf, FLOPPY_ADF_SIZE)) {
        df[0].hasDisk = 1;
        df[0].pra &= 0xFB;
        printf("DF0: disk inserted\n");
    } else if (df[0].mfmData) {
        memset(df[0].mfmData, 0, BOARD_MAP_FLOPPY_SIZE);
        df[0].mfmData[0] = 0x44;
        df[0].mfmData[1] = 0x89;
    }
    if (df1_on) {
        floppyConnect(1);
        /* As DF0 above: floppyInsert() waits for the drive's ID mode. */
        if (rom_flags & LINK_BOOT_DF1_EXT) {
            floppyMountExternal(1);
            df[1].hasDisk = 1;
            df[1].pra &= 0xFB;
            printf("DF1: flux image\n");
        } else if (adf1 && floppyMountADF(1, adf1, FLOPPY_ADF_SIZE)) {
            df[1].hasDisk = 1;
            df[1].pra &= 0xFB;
            printf("DF1: disk inserted\n");
        }
    }
    upload_set_running(true);
#ifdef FRANK_PARALLEL
    {   /* Both clocks start 16M slots (~5 s) before they wrap, so code
         * that does not take the wrap shows it at once, not after 20
         * minutes. */
        extern uint32_t par_cpu_base, par_cpu_odd;
        par_cpu_base = par_cpu_slot = par_dma_slot = 0xFF000000u;
        par_cpu_odd = 0;
    }
    __dmb();
    par_running = true;         /* core 1 starts the CPU */
#endif
    printf("Entering emulation loop\n");
    emulation_loop();
}
