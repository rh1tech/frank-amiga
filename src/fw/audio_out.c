// Audio output: the core's Paula ring to HDMI and to the board's analog output.
//
// pico-amiga's sample clock (its audio_out.c): a hardware alarm with a
// RAM-resident ISR at AMIGA_AUDIO_RATE, with a fractional period, reads the
// ring through audio_reader.h (dynamic rate control: the emulator fills it a
// frame at a time, paced by the display) and hands every sample to the HDMI
// data islands (hdmi_audio.c). frank-amiga: the analog side is frank-sdk's
// frank_audio (I2S DAC, PWM through the RC filter, the Next's TLV320, a PCM5122
// HAT, as the board has them) at the same rate; the tick batches samples into
// its ring and trims one in or out when that ring drifts from half full (the
// DAC's clock and the timer's differ by a few ppm).
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio_out.h"
#include "pico/stdlib.h"
#include "hardware/irq.h"
#include "hardware/timer.h"
#include "amiga.h"
#include "board.h"
#include "hdmi_audio.h"
#include "audio_reader.h"
#include "frank/audio.h"

volatile int16_t audio_volume_q8 = 256;

void audio_set_volume(int q8) { audio_volume_q8 = (int16_t)(q8 < 0 ? 0 : q8 > 256 ? 256 : q8); }

static const char *out_name = "none";
static bool analog;               // frank_audio runs

// ---- sample clock and output ---------------------------------------------------------
static const int16_t *ring;
static uint32_t ring_frames;
static au_reader_t reader;

static int      au_alarm = -1;
// The period is 1e6 / AMIGA_AUDIO_RATE us exactly (whole us + a remainder in
// 1/AMIGA_AUDIO_RATE us): HDMI announces 48 kHz against the pixel clock, and a
// rounded period feeds the sink more samples than it plays - its FIFO
// overflows now and then and it mutes for a quarter second (pico-amiga).
static uint32_t au_target;        // next alarm, microseconds (the 32-bit timer)
static uint32_t au_frac;          // its fraction, 1/AMIGA_AUDIO_RATE us
#define AU_PERIOD_US  (1000000u / AMIGA_AUDIO_RATE)
#define AU_PERIOD_REM (1000000u % AMIGA_AUDIO_RATE)

// The analog batch: frank_audio_write() takes it 32 frames at a time.
#define BATCH 32
static uint32_t batch[BATCH + 1];
static uint32_t batch_n;
static uint32_t trims_in, trims_out;

static inline void __not_in_flash_func(output)(int32_t sL, int32_t sR) {
    const int32_t vol = audio_volume_q8;
    sL = (sL * vol) >> 8;
    sR = (sR * vol) >> 8;
    hdmi_audio_push((int16_t)sL, (int16_t)sR);    // the HDMI islands take the same stream
    if (!analog) return;
    batch[batch_n++] = (uint32_t)(uint16_t)sL | (uint32_t)(uint16_t)sR << 16;
    if (batch_n < BATCH) return;
    // Keep frank_audio's ring about half full: a frame dropped when it runs
    // over three quarters, one repeated under a quarter.
    const unsigned free_ = frank_audio_free();
    unsigned n = BATCH;
    if (free_ < FRANK_AUDIO_RING / 4) { n--; trims_out++; }
    else if (free_ > FRANK_AUDIO_RING * 3 / 4) { batch[BATCH] = batch[BATCH - 1]; n++; trims_in++; }
    frank_audio_write(batch, n);
    batch_n = 0;
}

static uint32_t isr_cycles;
uint32_t audio_out_isr_cycles(void) { return isr_cycles; }
// Ticks on an empty ring (the last frame held) and frames jumped over (audio_out.h).
void audio_out_counts(uint32_t *hold, uint32_t *skip) { *hold = reader.held; *skip = reader.skipped; }
void audio_out_trims(uint32_t *in, uint32_t *out) { *in = trims_in; *out = trims_out; }

static void __not_in_flash_func(au_alarm_isr)(void) {
    const uint32_t c0 = board_cycles();
    const uint32_t bit = 1u << au_alarm;
    timer_hw->intr = bit;
    hw_clear_bits(&timer_hw->intf, bit);
    au_target += AU_PERIOD_US;
    au_frac += AU_PERIOD_REM;
    if (au_frac >= AMIGA_AUDIO_RATE) { au_frac -= AMIGA_AUDIO_RATE; au_target++; }
    const uint32_t target = au_target;
    timer_hw->alarm[au_alarm] = target;

    au_reader_next(&reader, ring, ring_frames, amiga_audio_write_pos());
    output(reader.l, reader.r);

    // An alarm fires only on an exact match, so a target already behind the
    // counter (a long IRQ-off stretch) would wait for the 32-bit wrap: force the
    // interrupt instead, and the ticks catch up back to back.
    if ((int32_t)(target - timer_hw->timerawl) <= 0) hw_set_bits(&timer_hw->intf, bit);
    isr_cycles += board_cycles() - c0;
}

void audio_out_start(const int16_t *audio_ring, uint32_t frames, int mode) {
    ring = audio_ring;
    ring_frames = frames;

    if (mode == AUDIO_OUT_HDMI) {
        analog = false;
        out_name = "HDMI";
    } else {
        analog = frank_audio_init(FRANK_AUDIO_AUTO, AMIGA_AUDIO_RATE) >= 0;
        out_name = analog ? frank_audio_name() : "HDMI";
        if (analog) {   // start half full: the trim has room both ways
            static const uint32_t silence[BATCH];
            for (unsigned i = 0; i < FRANK_AUDIO_RING / 2 / BATCH; i++) frank_audio_write(silence, BATCH);
        }
    }

    au_reader_start(&reader, amiga_audio_write_pos());
    au_alarm = hardware_alarm_claim_unused(true);
    const uint irq = hardware_alarm_get_irq_num(au_alarm);
    irq_set_exclusive_handler(irq, au_alarm_isr);
    irq_set_enabled(irq, true);
    au_target = timer_hw->timerawl + AU_PERIOD_US;
    au_frac = 0;
    const uint32_t bit = 1u << au_alarm;
    timer_hw->intr = bit;
    hw_set_bits(&timer_hw->inte, bit);
    timer_hw->alarm[au_alarm] = au_target;
}

const char *audio_out_name(void) { return out_name; }
