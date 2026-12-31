/* SPDX-License-Identifier: MIT
 * AETHER-1 — Top-level 4-Track (Drone + 3x 4-Voice Poly Rings) + Master Filter/Delay/Clouds + 2-Slot LFO Mod Matrix
 * Dual-core ready (Core 1: 3x Rings Tracks 2..4 | Core 0: Drone + Clouds + Mix + Master FX). */
#ifndef AETHER_ENGINE_H
#define AETHER_ENGINE_H

#include "aether_drone.h"
#include "aether_rings.h"
#include "aether_clouds.h"

#define AETHER_NUM_TRACKS     4u
#define AETHER_NUM_LFOS       4u
#define AETHER_DELAY_LEN      16384u  /* 64 KB stereo 16-bit = 0.74s @ 22.05kHz */

typedef enum {
    LFO_SHAPE_SINE = 0,
    LFO_SHAPE_TRI = 1,
    LFO_SHAPE_SAW = 2,
    LFO_SHAPE_RND = 3,      /* Stepped random (Sample & Hold) */
    LFO_SHAPE_SMOOTH = 4,   /* True C1-continuous smooth random glide */
    LFO_SHAPE_DRIFT = 5,    /* Organic wandering Brownian drift */
    LFO_SHAPE_COUNT = 6
} AetherLfoShape;

typedef enum {
    LFO_TRK_OFF = 0,
    LFO_TRK_DRONE = 1,
    LFO_TRK_TR2 = 2,
    LFO_TRK_TR3 = 3,
    LFO_TRK_TR4 = 4,
    LFO_TRK_MASTER = 5,
    LFO_TRK_COUNT = 6
} AetherLfoTargetTrack;

typedef struct {
    float rate;             /* 0..1 -> 0.04 Hz .. 8.0 Hz */
    uint8_t shape;          /* AetherLfoShape */
    float depth;            /* 0..1 */
    uint8_t target_track;   /* AetherLfoTargetTrack (0..5) */
    uint8_t target_param;   /* 0..5 (context-dependent per target_track) */
} AetherLfoParams;

typedef struct {
    float phase;
    float sh_val;
    float sh_target;
    float smooth_val;
    float value;            /* Live bipolar value (-1..+1) for UI meter */
} AetherLfoState;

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
    float delay_time;     /* 0..1 -> 40ms .. 700ms */
    float delay_feedback; /* 0..0.90 */
    float delay_tone;     /* 0..1 LP damping */
    float delay_mix;      /* 0..1 */
    float master_gain;    /* 0..1 */
} AetherMasterParams;

typedef struct {
    /* 4 Instruments: Track 1 Drone + Tracks 2..4 4-Voice Polyphonic Rings */
    AetherDrone drone;
    AetherRings rings[3];

    /* 2 Assignable LFOs (Basic setup + Target Track/Param routing) */
    AetherLfoParams lfo[AETHER_NUM_LFOS];
    AetherLfoState lfo_state[AETHER_NUM_LFOS];
    AetherRng lfo_rng;

    /* Per-block computed non-destructive modulation offsets */
    float mod_drone[3];         /* 0=cutoff, 1=harm, 2=detune */
    float mod_rings[3][4];      /* [track 0..2][0=struct, 1=bright, 2=damp, 3=pos] */
    float mod_mix_vol[4];
    float mod_mix_pan[4];
    float mod_master[6];        /* 0=flt_cut, 1=cld_pos, 2=cld_size, 3=cld_tex, 4=cld_mix, 5=dly_fb */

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
    float core1_rings_l[3][AETHER_MAX_BLOCK];
    float core1_rings_r[3][AETHER_MAX_BLOCK];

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

    /* 22.05kHz -> 44.1kHz resampler state */
    float prev_l;
    float prev_r;
    float dsp_out_l[AETHER_MAX_BLOCK];
    float dsp_out_r[AETHER_MAX_BLOCK];

    /* Peak metering (0..1) for 240x240 TFT UI */
    float track_peak[AETHER_NUM_TRACKS];
    float master_peak_l;
    float master_peak_r;
} AetherEngine;

void aether_engine_init(AetherEngine *eng);
void aether_engine_load_base(AetherEngine *eng);
void aether_engine_set_single_core_fallback(AetherEngine *eng, uint8_t fallback);

/* Track note triggers (track 0 = Drone, tracks 1..3 = Rings String/Membrane/Sympathetic) */
void aether_engine_note_on(AetherEngine *eng, uint8_t track, float midi_note, float velocity);
void aether_engine_note_off(AetherEngine *eng, uint8_t track);
void aether_engine_set_pressure(AetherEngine *eng, uint8_t track, float pressure);

/* Step LFO modulation matrix once per block BEFORE spawning Core 1 */
void aether_engine_tick_lfos(AetherEngine *eng, size_t dsp_frames);

/* True 50/50 Dual-Core DSP split */
void aether_engine_render_core1(AetherEngine *eng, size_t dsp_frames);
void aether_engine_render_core0_parallel(AetherEngine *eng, size_t dsp_frames);
void aether_engine_finish_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);
void aether_engine_render_core0_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);

/* Single-call convenience renderers */
void aether_engine_render_dsp_32k(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames);
void aether_engine_render_44k_s24(AetherEngine *eng, int32_t *out_lr, size_t out_frames, uint32_t master_q12);

#endif /* AETHER_ENGINE_H */
