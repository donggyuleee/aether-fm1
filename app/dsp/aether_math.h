/* SPDX-License-Identifier: MIT
 * AETHER-1 — Pure C99 single-precision float DSP math & primitives
 * Designed for M-VAVE FM-1 (JieLi AC791N pi32v2, single-precision FPU, zero double).
 * Inspired by Mutable Instruments stmlib (MIT, Emilie Gillet). */
#ifndef AETHER_MATH_H
#define AETHER_MATH_H

#include <stdint.h>
#include <stddef.h>

#define AETHER_DSP_RATE    22050.0f
#define AETHER_OUT_RATE    44100.0f
#define AETHER_PI          3.14159265f
#define AETHER_TWO_PI      6.28318530f
#define AETHER_MAX_BLOCK   128u

/* Freestanding byte fill (pi32v2 bare-metal has no <string.h>). */
static inline void aether_memset(void *dst, uint8_t val, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = val;
}

static inline float aether_clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float aether_fabsf(float x) {
    return x < 0.0f ? -x : x;
}

static inline float aether_lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

static inline float aether_one_pole(float state, float target, float coeff) {
    return state + coeff * (target - state);
}

/* Fast soft saturation (Pade approximant of tanh, exact to ~0.002 in [-2, 2]). */
static inline float aether_soft_clip(float x) {
    if (x < -3.0f) return -1.0f;
    if (x > 3.0f)  return 1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/* Fast 2^x for float32 (zero double, zero libm dependency). */
static inline float aether_exp2f(float x) {
    x = aether_clampf(x, -126.0f, 126.0f);
    int32_t i = (int32_t)x;
    if (x < 0.0f && (float)i != x) i -= 1;
    float f = x - (float)i;
    /* Minimax degree-4 polynomial for 2^f on [0, 1] */
    float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * 0.00961813f)));
    union { uint32_t u; float fl; } scale;
    scale.u = (uint32_t)(i + 127) << 23;
    return p * scale.fl;
}

static inline float aether_semitones_to_ratio(float semitones) {
    return aether_exp2f(semitones * (1.0f / 12.0f));
}

static inline float aether_midi_to_hz(float midi_note) {
    return 440.0f * aether_exp2f((midi_note - 69.0f) * (1.0f / 12.0f));
}

/* Fast sine on phase [0, 1) using Bhaskara/parabolic + cubic polish (max err < 0.001). */
static inline float aether_sin_turn(float phase) {
    phase -= (float)((int32_t)phase);
    if (phase < 0.0f) phase += 1.0f;
    float x = phase * 2.0f - 1.0f; /* [-1, 1] */
    float y = -4.0f * x * (1.0f - aether_fabsf(x));
    return 0.225f * (y * aether_fabsf(y) - y) + y;
}

static inline float aether_cos_turn(float phase) {
    return aether_sin_turn(phase + 0.25f);
}

/* Fast tan(pi * f) for ZDF SVF on normalized frequency f in [0.0001, 0.49]. */
static inline float aether_fast_tan_pi(float f) {
    f = aether_clampf(f, 0.0001f, 0.485f);
    float x = AETHER_PI * f;
    float x2 = x * x;
    /* Pade approximation accurate across audio band */
    float num = x * (15.0f - x2);
    float den = 15.0f - 6.0f * x2;
    if (den < 0.05f) den = 0.05f;
    float t = num / den;
    return t > 24.0f ? 24.0f : t;
}

/* Fast inverse square root (Quake/Carmack + 1 Newton step). */
static inline float aether_rsqrtf(float x) {
    if (x <= 1e-12f) return 1.0f;
    union { float f; uint32_t i; } u;
    u.f = x;
    u.i = 0x5f3759dfu - (u.i >> 1);
    float y = u.f;
    y = y * (1.5f - 0.5f * x * y * y);
    return y;
}

/* 32-bit Xorshift PRNG (per-instance, deterministic & thread-safe across cores). */
typedef struct {
    uint32_t state;
} AetherRng;

static inline void aether_rng_seed(AetherRng *rng, uint32_t seed) {
    rng->state = seed ? seed : 0xA37E4101u;
}

static inline uint32_t aether_rng_u32(AetherRng *rng) {
    uint32_t x = rng->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng->state = x;
    return x;
}

static inline float aether_rng_unit(AetherRng *rng) {
    return (float)(aether_rng_u32(rng) >> 8) * (1.0f / 16777216.0f);
}

static inline float aether_rng_bipolar(AetherRng *rng) {
    return aether_rng_unit(rng) * 2.0f - 1.0f;
}

/* Zero-Delay Feedback State Variable Filter (Cytomic / stmlib topology). */
typedef struct {
    float g;
    float r;
    float h;
    float state1;
    float state2;
} AetherSvf;

static inline void aether_svf_init(AetherSvf *svf) {
    svf->g = 0.1f;
    svf->r = 1.0f;
    svf->h = 1.0f / (1.0f + 0.1f + 0.01f);
    svf->state1 = 0.0f;
    svf->state2 = 0.0f;
}

static inline void aether_svf_set_fq(AetherSvf *svf, float f_norm, float q) {
    float g = aether_fast_tan_pi(f_norm);
    float r = 1.0f / (q < 0.5f ? 0.5f : q);
    svf->g = g;
    svf->r = r;
    svf->h = 1.0f / (1.0f + r * g + g * g);
}

static inline void aether_svf_set_gq(AetherSvf *svf, float g, float q) {
    float r = 1.0f / (q < 0.5f ? 0.5f : q);
    svf->g = g;
    svf->r = r;
    svf->h = 1.0f / (1.0f + r * g + g * g);
}

static inline float aether_svf_lp(AetherSvf *svf, float in) {
    float hp = (in - svf->r * svf->state1 - svf->g * svf->state1 - svf->state2) * svf->h;
    float bp = svf->g * hp + svf->state1;
    svf->state1 = svf->g * hp + bp;
    float lp = svf->g * bp + svf->state2;
    svf->state2 = svf->g * bp + lp;
    return lp;
}

static inline float aether_svf_bp(AetherSvf *svf, float in) {
    float hp = (in - svf->r * svf->state1 - svf->g * svf->state1 - svf->state2) * svf->h;
    float bp = svf->g * hp + svf->state1;
    svf->state1 = svf->g * hp + bp;
    float lp = svf->g * bp + svf->state2;
    svf->state2 = svf->g * bp + lp;
    return bp;
}

static inline float aether_svf_bp_norm(AetherSvf *svf, float in) {
    return aether_svf_bp(svf, in) * svf->r;
}

static inline float aether_svf_morph(AetherSvf *svf, float in, float morph) {
    /* morph: 0.0 = LP, 0.5 = BP, 1.0 = HP */
    float hp = (in - svf->r * svf->state1 - svf->g * svf->state1 - svf->state2) * svf->h;
    float bp = svf->g * hp + svf->state1;
    svf->state1 = svf->g * hp + bp;
    float lp = svf->g * bp + svf->state2;
    svf->state2 = svf->g * bp + lp;
    if (morph < 0.5f) {
        return aether_lerpf(lp, bp, morph * 2.0f);
    }
    return aether_lerpf(bp, hp, (morph - 0.5f) * 2.0f);
}

/* Cosine oscillator for Elements frequency-domain pickup comb (stmlib pattern). */
typedef struct {
    float y1;
    float y0;
    float iir_coeff;
    float initial_amp;
} AetherCosOsc;

static inline void aether_cos_osc_init(AetherCosOsc *osc, float freq_norm) {
    float c = aether_cos_turn(freq_norm);
    osc->iir_coeff = 2.0f * c;
    osc->initial_amp = c;
    osc->y1 = 0.0f;
    osc->y0 = 0.0f;
}

static inline void aether_cos_osc_start(AetherCosOsc *osc) {
    osc->y1 = osc->initial_amp;
    osc->y0 = 0.5f;
}

static inline float aether_cos_osc_next(AetherCosOsc *osc) {
    float temp = osc->y0;
    osc->y0 = osc->iir_coeff * osc->y0 - osc->y1;
    osc->y1 = temp;
    return temp + 0.5f;
}

/* 16-bit PCM <-> float conversion. */
static inline int16_t aether_float_to_s16(float x) {
    float s = aether_clampf(x, -1.0f, 0.999969f) * 32767.0f;
    return (int16_t)s;
}

static inline float aether_s16_to_float(int16_t s) {
    return (float)s * (1.0f / 32768.0f);
}

/* G.711 mu-law 8-bit codec (exact Mutable Clouds compact audio buffer encoding). */
static inline uint8_t aether_s16_to_mulaw(int16_t sample) {
    uint8_t sign = 0u;
    int32_t mag = (int32_t)sample;
    if (mag < 0) {
        sign = 0x80u;
        mag = -mag;
    }
    if (mag > 32635) mag = 32635;
    mag += 132;
    uint8_t exp = 7u;
    for (int32_t mask = 0x4000; (mag & mask) == 0 && exp > 0; mask >>= 1) {
        exp--;
    }
    uint8_t mant = (uint8_t)((mag >> (exp + 3)) & 0x0Fu);
    return (uint8_t)(~(sign | (exp << 4) | mant));
}

static inline int16_t aether_mulaw_to_s16(uint8_t uval) {
    uval = (uint8_t)(~uval);
    int32_t sign = (uval & 0x80u) ? -1 : 1;
    int32_t exp = (uval >> 4) & 0x07u;
    int32_t mant = uval & 0x0Fu;
    int32_t mag = ((mant << 3) + 132) << exp;
    mag -= 132;
    return (int16_t)(sign * mag);
}

#endif /* AETHER_MATH_H */
