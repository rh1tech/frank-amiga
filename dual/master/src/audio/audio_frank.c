/*
 * frank-amiga, two chips — master: the audio.h calls this firmware makes, on
 * frank-sdk's frank_audio (the Next's TLV320DAC3100 over I2S, set up over I2C
 * once BCLK runs). Replaces the copied PIO I2S driver (audio.c). The samples
 * are 16-bit stereo, left in the low half, as before.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "audio.h"

#include <string.h>

#include "frank/audio.h"

static uint32_t rate = 48000;
static uint32_t volume = 256;          /* 0..256, applied here (frank_audio's is a shift) */
volatile uint32_t audio_starved;

void audio_init(void) { frank_audio_init(FRANK_AUDIO_I2S, rate); }

void audio_set_rate(uint32_t hz) {
    if (hz == rate) return;
    rate = hz;
    frank_audio_switch(FRANK_AUDIO_I2S, rate);
}
uint32_t audio_get_rate(void) { return rate; }
void audio_set_volume(uint32_t vol) { volume = vol > 256 ? 256 : vol; }
uint32_t audio_get_volume(void) { return volume; }

uint32_t audio_space(void) { return frank_audio_free() * 4u; }
uint32_t audio_frames_played(void) { return frank_audio_consumed(); }
uint32_t audio_queued(void) { return (FRANK_AUDIO_RING - frank_audio_free()) * 4u; }
void audio_flush(void) {}

uint32_t audio_write(const void *pcm, uint32_t bytes) {
    const uint32_t *src = (const uint32_t *)pcm;
    uint32_t n = bytes / 4u, done = 0;
    uint32_t buf[64];
    while (done < n) {
        uint32_t k = n - done < 64 ? n - done : 64;
        for (uint32_t i = 0; i < k; i++) {
            const uint32_t w = src[done + i];
            const int32_t l = ((int16_t)(w & 0xFFFF) * (int32_t)volume) >> 8;
            const int32_t r = ((int16_t)(w >> 16) * (int32_t)volume) >> 8;
            buf[i] = (uint16_t)l | (uint32_t)(uint16_t)r << 16;
        }
        const unsigned took = frank_audio_write(buf, k);
        done += took;
        if (took < k) break;
    }
    return done * 4u;
}
