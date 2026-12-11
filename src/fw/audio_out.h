// The core's audio ring to HDMI and the board's analog output (audio_out.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// AUDIO_OUT_AUTO: the analog output frank-sdk finds (I2S DAC, PWM, the board's
// codec), and HDMI; AUDIO_OUT_HDMI: HDMI only.
enum { AUDIO_OUT_AUTO = 0, AUDIO_OUT_HDMI = 1 };
// Start playing `ring` (interleaved stereo int16, `frames` a power of two) at
// AMIGA_AUDIO_RATE.
void audio_out_start(const int16_t *ring, uint32_t frames, int mode);
// Output volume, Q8: 256 = full scale, 0 = silent.  Applies to every output,
// HDMI audio included (hdmi_audio.c reads it).
void audio_set_volume(int q8);
extern volatile int16_t audio_volume_q8;
const char *audio_out_name(void);
// clk_sys cycles spent in the sample tick's interrupt so far (wraps).
uint32_t audio_out_isr_cycles(void);
void     audio_out_counts(uint32_t *hold, uint32_t *skip);   // running totals
void     audio_out_trims(uint32_t *in, uint32_t *out);       // analog ring trims, running totals

#ifdef __cplusplus
}
#endif
