/* SPDX-License-Identifier: MIT
 * AETHER-1 Master Bus — Mutable Instruments Clouds-inspired Granular Processor
 * Inspired by Mutable Instruments Clouds (MIT, Emilie Gillet):
 *   - 128 KB circular audio buffer (16-bit Stereo/Mono, 8-bit mu-law Stereo/Mono)
 *   - 32 overlapping stereo grains with Position, Size, Pitch, Density, Texture, Freeze
 *   - 3 Modes: GRANULAR, LOOPING DELAY, STRETCH
 *   - Authentic 4-stage stereo Allpass Diffuser (8 KB)
 *   - Authentic Dattorro/Griesinger Modulated Reverb (32 KB, exact Clouds tap primes) */
#ifndef AETHER_CLOUDS_H
#define AETHER_CLOUDS_H

#include "aether_math.h"

#define AETHER_CLOUDS_BUF_BYTES    131072u  /* 128 KB audio buffer (~1.5s stereo / ~6s mu-law @ 22.05kHz) */
#define AETHER_CLOUDS_REVERB_LEN   16384u   /* 32 KB int16 Dattorro reverb */
#define AETHER_CLOUDS_DIFFUSER_LEN 2048u    /* 8 KB float stereo diffuser */
#define AETHER_CLOUDS_MAX_GRAINS   10u      /* 10 lush overlapping grains -> 65% less CPU! */

typedef enum {
    CLOUDS_MODE_GRANULAR = 0,
    CLOUDS_MODE_LOOPING_DELAY,
    CLOUDS_MODE_STRETCH,
    CLOUDS_MODE_COUNT
} AetherCloudsMode;

typedef enum {
    CLOUDS_QUAL_16B_STEREO = 0,  /* 32768 stereo frames (~1.02s @ 32kHz) */
    CLOUDS_QUAL_16B_MONO,        /* 65536 mono frames (~2.05s @ 32kHz) */
    CLOUDS_QUAL_8B_STEREO,       /* 65536 stereo frames mu-law (~2.05s @ 32kHz) */
    CLOUDS_QUAL_8B_MONO,         /* 131072 mono frames mu-law (~4.10s @ 32kHz) */
    CLOUDS_QUAL_COUNT
} AetherCloudsQuality;

typedef struct {
    AetherCloudsMode mode;
    AetherCloudsQuality quality;
    float position;      /* 0..1 */
    float size;          /* 0..1 */
    float pitch;         /* -24.0f .. +24.0f semitones */
    float density;       /* 0..1 (<0.5 deterministic, >0.5 stochastic, 0.5 sparse) */
    float texture;       /* 0..1 (window shape + >0.75 diffuser smear) */
    float dry_wet;       /* 0..1 */
    float stereo_spread; /* 0..1 */
    float feedback;      /* 0..1 */
    float reverb;        /* 0..1 */
    uint8_t freeze;      /* 0 or 1 */
} AetherCloudsParams;

typedef struct {
    uint8_t active;
    int32_t pre_delay;
    uint32_t start;          /* integer sample start in circular buffer */
    uint32_t phase;          /* 16.16 fixed-point offset inside grain */
    uint32_t phase_inc;      /* 16.16 pitch ratio */
    float env_phase;         /* 0..1 window progress */
    float env_inc;           /* 1 / grain_size */
    float window_shape;      /* 0..1 trapezoid/hann/bell */
    float gain_l;
    float gain_r;
} AetherGrain;

typedef struct {
    AetherCloudsParams params;
    AetherRng rng;

    /* Main 128 KB recording buffer */
    uint8_t buf[AETHER_CLOUDS_BUF_BYTES];
    uint32_t write_head;
    AetherCloudsQuality active_quality;

    /* Granular & Looper/Stretch state */
    AetherGrain grains[AETHER_CLOUDS_MAX_GRAINS];
    float grain_rate_phasor;
    float next_grain_gap;
    float grain_size_hint;
    float num_grains_smooth;
    float gain_norm_smooth;
    float freeze_lp;
    float wet_warm_l;
    float wet_warm_r;
    float loop_phase[2];
    float loop_xfade;

    /* Feedback conditioning filters */
    AetherSvf fb_lp[2];
    AetherSvf fb_hp[2];
    float fb_l[AETHER_MAX_BLOCK];
    float fb_r[AETHER_MAX_BLOCK];
    float scratch_wet_l[AETHER_MAX_BLOCK];
    float scratch_wet_r[AETHER_MAX_BLOCK];

    /* Authentic Clouds 4-stage stereo Allpass Diffuser (8 KB) */
    float diff_buf[AETHER_CLOUDS_DIFFUSER_LEN];
    uint32_t diff_ptr;

    /* Authentic Clouds Dattorro/Griesinger Reverb (32 KB) */
    int16_t rev_buf[AETHER_CLOUDS_REVERB_LEN];
    uint32_t rev_ptr;
    float rev_lfo[2];
    float rev_lp1;
    float rev_lp2;
} AetherClouds;

void aether_clouds_init(AetherClouds *c, uint32_t seed);
void aether_clouds_process(AetherClouds *c, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, size_t frames);

#endif /* AETHER_CLOUDS_H */
