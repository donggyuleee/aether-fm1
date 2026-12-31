/* SPDX-License-Identifier: MIT
 * AETHER-1 — Top-level 4-Track + Master Filter/Delay/Clouds Engine
 * Dual-core ready (Core 1: Elements Tracks 2..4 | Core 0: Drone + Mix + Master FX). */
#ifndef AETHER_ENGINE_H
#define AETHER_ENGINE_H

#include "aether_drone.h"
#include "aether_elements.h"
#include "aether_clouds.h"

#define AETHER_NUM_TRACKS     4u
#define AETHER_DELAY_LEN      16384u  /* 64 KB stereo 16-bit = 0.512s @ 32kHz */

typedef struct {
    float volume;       /* 0..1 */
    float pan;          /* -1..+1 */
    float delay_send;   /* 0..1 */
    float clouds_send;  /* 0..1 */
    uint8_t mute;
} AetherTrackMix;

typedef struct {
    float filter_cutoff;  /* 0..1 */
    float filter_reso;    /* 0..1 */
    float filter_morph;   /* 0=LP, 0.5=BP, 1=HP */
    float delay_time;     /* 0..1 -> 40ms .. 500ms */
    float delay_feedback; /* 0..0.92 */
    float delay_tone;     /* 0..1 LP damping */
    float delay_mix;      /* 0..1 */
    float master_gain;    /* 0..1 */
} AetherMasterParams;

typedef struct {
    /* 4 Instruments */
    AetherDrone drone;
    AetherElements elem[3];

    /* Mixer & Master FX */
    AetherTrackMix mix[AETHER_NUM_TRACKS];
    AetherMasterParams master;
    AetherClouds clouds;

    /* Global Master SVF Filter */
    AetherSvf master_svf_l;
    AetherSvf master_svf_r;

    /* Dedicated Stereo Ping-Pong Delay (64 KB) */
    int16_t delay_buf[2][AETHER_DELAY_LEN];
    uint32_t delay_ptr;
    float delay_lp_l;
    float delay_lp_r;

    /* Core 1 -> Core 0 isolated output buffers (zero race!) */
    float core1_elem_l[3][AETHER_MAX_BLOCK];
    float core1_elem_r[3][AETHER_MAX_BLOCK];

    /* Core 0 mix/FX scratch buffers (off IRQ stack -> keeps _sstack < 400 B!) */
    float scratch_drone_l[AETHER_MAX_BLOCK];
    float scratch_drone_r[AETHER_MAX_BLOCK];
    float scratch_dry_l[AETHER_MAX_BLOCK];
    float scratch_dry_r[AETHER_MAX_BLOCK];
    float scratch_del_l[AETHER_MAX_BLOCK];
    float scratch_del_r[AETHER_MAX_BLOCK];
    float scratch_cld_in_l[AETHER_MAX_BLOCK];
    float scratch_cld_in_r[AETHER_MAX_BLOCK];
    float scratch_cld_out_l[AETHER_MAX_BLOCK];
    float scratch_cld_out_r[AETHER_MAX_BLOCK];

    /* 32kHz -> 44.1kHz resampler state */
    float src_phase;
    float prev_l;
    float prev_r;
    float curr_l;
    float curr_r;
    float dsp_out_l[AETHER_MAX_BLOCK];
    float dsp_out_r[AETHER_MAX_BLOCK];
    uint32_t dsp_read_idx;
    uint32_t dsp_avail;

    /* Peak metering (0..1) for 240x240 TFT UI */
    float track_peak[AETHER_NUM_TRACKS];
    float master_peak_l;
    float master_peak_r;
} AetherEngine;

void aether_engine_init(AetherEngine *eng);
void aether_engine_load_preset(AetherEngine *eng, uint8_t preset_id);
void aether_engine_set_single_core_fallback(AetherEngine *eng, uint8_t fallback);

/* Track note triggers (track 0 = Drone, tracks 1..3 = Elements A/B/C) */
void aether_engine_note_on(AetherEngine *eng, uint8_t track, float midi_note, float velocity);
void aether_engine_note_off(AetherEngine *eng, uint8_t track);
void aether_engine_set_pressure(AetherEngine *eng, uint8_t track, float pressure);

/* True 50/50 Dual-Core DSP split:
 *   1. Launch aether_engine_render_core1() on CPU1 (Elements Tracks 2..4)
 *   2. Simultaneously run aether_engine_render_core0_parallel() on CPU0 (Drone + Clouds!)
 *   3. Wait for CPU1, then call aether_engine_finish_mix_fx() on CPU0 (Mix + Filter + Delay + Blend) */
void aether_engine_render_core1(AetherEngine *eng, size_t dsp_frames);
void aether_engine_render_core0_parallel(AetherEngine *eng, size_t dsp_frames);
void aether_engine_finish_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);
void aether_engine_render_core0_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);

/* Single-call convenience renderers:
 *  - render_dsp_32k: renders at native 32 kHz (runs core1 + core0 sequentially)
 *  - render_44k_s24: renders FM-1 native 44.1 kHz 24-bit interleaved stereo (Q23) */
void aether_engine_render_dsp_32k(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);
void aether_engine_render_44k_s24(AetherEngine *eng, int32_t *out_lr, size_t out_frames, uint32_t master_q12);

#endif /* AETHER_ENGINE_H */
