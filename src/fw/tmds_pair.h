#pragma once
// TMDS character-pair construction for the identical-colour case.
//
// From pico-speccy src/drivers/hdmi/tmds_pair.h: for a pixel-doubled colour
// the two characters must have one-counts summing to 10 (DC balance without a
// running-disparity counter); the second may be v +-1 to get there.
// frank-amiga: every character in the form an encoder sends from balance
// (tmds_canon), the pair PicoDVI's.
#include <stdint.h>
#include <stdbool.h>

// 9-bit transition-minimised word: bits 0-7 = q_m, bit 8 = 1 when XOR was used.
static uint16_t tmds_qm(const uint8_t d8) {
    int s1 = 0;
    for (int i = 0; i < 8; i++) s1 += (d8 & (1 << i)) ? 1 : 0;
    const bool is_xnor = (s1 > 4) || ((s1 == 4) && ((d8 & 1) == 0));
    uint16_t q = d8 & 1;
    for (int i = 1; i < 8; i++) {
        const uint16_t prev = (q >> (i - 1)) & 1;
        const uint16_t di = (d8 >> i) & 1;
        const uint16_t bit = is_xnor ? (uint16_t)(1u - (prev ^ di)) : (uint16_t)(prev ^ di);
        q |= (uint16_t)(bit << i);
    }
    if (!is_xnor) q |= 1u << 8;
    return q;
}

// The two legal 10-bit characters for a q_m: D9=0 sends q_m as is, D9=1 sends it
// inverted (D8, the XOR flag, is never inverted).
static inline uint16_t tmds_rep(const uint16_t q, const int invert) {
    return invert ? (uint16_t)((1u << 9) | (q & 0x100u) | ((~q) & 0xFFu)) : q;
}

static inline int tmds_ones(const uint16_t c) {
    return __builtin_popcount((unsigned)c & 0x3FFu);
}

// frank-amiga: the character a DVI encoder sends for q_m when the running
// disparity is zero, as it is after every control period: D9 = !D8 (the other
// representation needs a disparity built up). frank-sdk's hdmi_pio and
// PicoDVI build their tables from these; pico-speccy's pairs, which were not,
// gave colour bars on the bench's MS2130 capture card ("USB Video").
static inline uint16_t tmds_canon(const uint16_t q) {
    return tmds_rep(q, !(q & 0x100u));
}

// Bit transitions inside a character. An encoder's data characters have at
// most 5; a sink takes 7 or more for a control period (DE low) - mid-line, the
// MS2130 above lost the signal over the hires pairs that had them.
static inline int tmds_transitions(const uint16_t c) {
    return __builtin_popcount((unsigned)(c ^ (c >> 1)) & 0x1FFu);
}

// The two characters a pair may use for level v: the encoder's own (tmds_qm's
// XOR/XNOR choice, from balance) and the PicoDVI twin of v ^ 1's (its data
// bits inverted, which decodes to v). A character of v in the coding the
// encoder would not pick also decodes right, but the MS2130 lost the signal
// over hires pairs made of those.
static inline void tmds_pair_chars(const uint8_t v, uint16_t c[2]) {
    c[0] = tmds_canon(tmds_qm(v));
    c[1] = (uint16_t)(tmds_canon(tmds_qm((uint8_t)(v ^ 1u))) ^ 0xFFu);
}

// Peak |running disparity| inside a pair, starting from balance — the baseline
// wander the sink's DC restore has to follow.
static int tmds_pair_swing(const uint16_t a, const uint16_t b) {
    int rd = 0, peak = 0;
    for (int k = 0; k < 20; k++) {
        const uint16_t c = (k < 10) ? a : b;
        rd += ((c >> (k % 10)) & 1) ? 1 : -1;
        const int m = (rd < 0) ? -rd : rd;
        if (m > peak) peak = m;
    }
    return peak;
}

// Longest run of identical bits, counted over TWO periods because the pair
// repeats across a run of same-coloured pixels (the wrap can be the worst spot)
// — how long the receiver's CDR coasts without an edge.
static int tmds_pair_run(const uint16_t a, const uint16_t b) {
    int best = 0, run = 0, prev = -1;
    for (int k = 0; k < 40; k++) {
        const int i = k % 20;
        const uint16_t c = (i < 10) ? a : b;
        const int bit = (c >> (i % 10)) & 1;
        run = (bit == prev) ? run + 1 : 1;
        prev = bit;
        if (run > best) best = run;
    }
    return (best > 20) ? 20 : best;
}

// The balanced pair for value v (frank-amiga: PicoDVI's): v's character as an
// encoder sends it from balance, then the same with the eight data bits
// inverted - also in that form, decoding to v ^ 1, and the one-counts sum to 10
// whatever v is. Palette-setup work only — the ISR and the DMA path never see it.
static void tmds_balanced_pair(const uint8_t v, uint16_t *first, uint16_t *second) {
    *first = tmds_canon(tmds_qm(v));
    *second = *first ^ 0xFFu;
}
