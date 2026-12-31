/* SPDX-License-Identifier: MIT
 * AETHER-1 Tracks 2..4 — Physical Modeling Voice
 * Inspired by Mutable Instruments Elements & Rings (MIT, Emilie Gillet):
 *   - 3-part Exciter: Bow (friction), Blow (breath/flow), Strike (mallet/plectrum/particles)
 *   - 3 selectable Resonator models:
 *       1) MODAL       : 16..32 ZDF SVF modes + 6 bowed waveguide modes + Cosine pickup stereo
 *       2) STRING      : Hermite waveguide string + allpass dispersion + damping + comb pickup
 *       3) SYMPATHETIC : 3 coupled harmonic strings (root, 5th, octave/chord) */
#ifndef AETHER_ELEMENTS_H
#define AETHER_ELEMENTS_H

#include "aether_math.h"

#define AETHER_MAX_MODES        16u
#define AETHER_BOWED_MODES      4u
#define AETHER_BOW_DELAY_LEN    512u   /* 512 samples @ 22.05kHz -> ~43Hz min */
#define AETHER_STRING_DELAY_LEN 1024u  /* 1024 samples @ 22.05kHz -> ~21.5Hz min */
#define AETHER_AP_DELAY_LEN     256u
#define AETHER_NUM_SYMP_STRINGS 3u

typedef enum {
    ELEM_RES_MODAL = 0,
    ELEM_RES_STRING,
    ELEM_RES_SYMPATHETIC,
    ELEM_RES_COUNT
} AetherElemModel;

typedef struct {
    AetherElemModel model;
    /* Exciter parameters (Mutable Elements top panel) */
    float exciter_envelope_shape; /* Contour 0..1 */
    float bow_level;              /* 0..1 */
    float bow_timbre;             /* 0..1 */
    float blow_level;             /* 0..1 */
    float blow_timbre;            /* 0..1 */
    float blow_meta;              /* Flow / granular turbulence 0..1 */
    float strike_level;           /* 0..1 */
    float strike_timbre;          /* 0..1 */
    float strike_meta;            /* 0..0.33 mallet, 0.33..0.66 plectrum, 0.66..1 particles */
    /* Resonator parameters (Mutable Elements bottom panel) */
    float geometry;               /* 0..1: stiffness / chord structure */
    float brightness;             /* 0..1: high-frequency modal/string retention */
    float damping;                /* 0..1: decay time (up to long ambient sustain) */
    float position;               /* 0..1: excitation/pickup point */
    float stereo_spread;          /* 0..1: center/sides stereo width */
} AetherElemParams;

typedef struct {
    int16_t buf[AETHER_STRING_DELAY_LEN];
    int16_t ap_buf[AETHER_AP_DELAY_LEN];
    uint16_t write_ptr;
    uint16_t ap_ptr;
    float delay_smooth;
    float lp_state;
    float dc_x1;
    float dc_y1;
    float ap_state;
    AetherSvf damp_svf;
} AetherStringLine;

typedef struct {
    AetherElemParams params;
    AetherRng rng;

    /* Performance state */
    float midi_note;
    float frequency;     /* normalized f0 / 32000 */
    float strength;      /* velocity / key pressure 0..1 */
    uint8_t gate;
    uint8_t prev_gate;
    uint8_t resolution;  /* active modes: 24..28 on dual-core, 16 on fallback */

    /* Exciter state */
    float env_val;
    float blow_meta_lfo;
    AetherSvf blow_svf;
    AetherSvf strike_svf;
    AetherSvf bow_svf;
    uint32_t plectrum_delay;
    uint32_t particle_delay;
    float particle_state;
    float particle_range;

    /* Modal Resonator state (Elements Resonator) */
    AetherSvf mode_svf[AETHER_MAX_MODES];
    AetherSvf bow_svf_mode[AETHER_BOWED_MODES];
    int16_t bow_delay[AETHER_BOWED_MODES][AETHER_BOW_DELAY_LEN];
    uint16_t bow_ptr[AETHER_BOWED_MODES];
    uint16_t bow_len[AETHER_BOWED_MODES];
    float bow_signal;
    float prev_position;
    float stereo_lfo_phase;
    uint32_t clock_div;

    /* Waveguide String / Sympathetic Strings state (Elements String / Rings) */
    AetherStringLine strings[AETHER_NUM_SYMP_STRINGS];

    /* DC blocker & idle auto-sleep */
    float out_dc_x;
    float out_dc_y;
    uint16_t idle_blocks;
    uint8_t sleeping;

    /* Per-voice scratch buffers (off stack -> keeps Core 1 stack < 300 B!) */
    float scratch_excite[AETHER_MAX_BLOCK];
    float scratch_bow_str[AETHER_MAX_BLOCK];
    float scratch_center[AETHER_MAX_BLOCK];
    float scratch_sides[AETHER_MAX_BLOCK];
    float scratch_mode_amp[AETHER_MAX_MODES];
    float scratch_wc[AETHER_MAX_MODES];
    float scratch_ws[AETHER_MAX_MODES];
} AetherElements;

void aether_elements_init(AetherElements *e, uint32_t seed);
void aether_elements_set_resolution(AetherElements *e, uint8_t modes);
void aether_elements_note_on(AetherElements *e, float midi_note, float velocity);
void aether_elements_note_off(AetherElements *e);
void aether_elements_set_pressure(AetherElements *e, float pressure);
void aether_elements_render(AetherElements *e, float *out_l, float *out_r, size_t frames);

#endif /* AETHER_ELEMENTS_H */
