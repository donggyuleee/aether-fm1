/* SPDX-License-Identifier: MIT
 * AETHER-1 — Mutable Instruments Rings-Inspired 4-Voice Polyphonic Resonator
 * Pure single-precision C99, freestanding (no libm / no <string.h>), zero heap.
 *
 * Models:
 *   0: STRING      (Karplus-Strong waveguide + dispersion / curved bridge + comb pickup)
 *   1: MEMBRANE    (Modal resonator bank: warm marimba / membrane / singing bowl / bell)
 *   2: SYMPATHETIC (Dual coupled sympathetic strings per voice with Rings chord intervals)
 *
 * Polyphony: 1, 2, or 4 voices per track with automatic idle voice sleep (0 CPU when silent). */
#ifndef AETHER_RINGS_H
#define AETHER_RINGS_H

#include "aether_math.h"

#define AETHER_RINGS_MAX_POLY    4u
#define AETHER_RINGS_MAX_MODES   20u
#define AETHER_RINGS_DELAY_LEN   512u   /* 22050 / 512 = 43.1 Hz (F1) */
#define AETHER_RINGS_PLUCK_LEN   128u

typedef enum {
    RINGS_MODEL_STRING = 0,      /* Track 2 Base: Karplus-Strong + Dispersion String */
    RINGS_MODEL_MEMBRANE = 1,    /* Track 3 Base: Warm Modal Membrane / Marimba / Bell */
    RINGS_MODEL_SYMPATHETIC = 2, /* Track 4 Base: Coupled Sympathetic Strings */
    RINGS_MODEL_COUNT = 3
} AetherRingsModel;

typedef struct {
    AetherRingsModel model;
    uint8_t polyphony;      /* 1, 2, or 4 voices */
    int8_t transpose;       /* Semitone offset (e.g. -12 for Track 4 one octave down) */
    float structure;        /* 0..1: dispersion / modal stiffness / sympathetic interval */
    float brightness;       /* 0..1: exciter + resonator high-frequency energy */
    float damping;          /* 0..1: short percussive pluck .. lush long tail */
    float position;         /* 0..1: pluck / strike position (woody .. hollow) */
    float exciter_tone;     /* 0..1: soft felt mallet .. crisp pluck .. bright click */
    float detune;           /* 0..1: gentle stereo/chorus detune warmth */
} AetherRingsParams;

typedef struct {
    /* Shared waveguide delay lines:
     *  - STRING:      delay_a = main string, delay_b = dispersion allpass
     *  - SYMPATHETIC: delay_a = primary string, delay_b = coupled sympathetic string */
    float delay_a[AETHER_RINGS_DELAY_LEN];
    float delay_b[AETHER_RINGS_DELAY_LEN];
    uint32_t ptr_a;
    uint32_t ptr_b;

    /* Rings Plucker exciter */
    float pluck_buf[AETHER_RINGS_PLUCK_LEN];
    uint32_t pluck_ptr;
    uint32_t pluck_rem;
    float pluck_delay;
    float pluck_gain;
    float pluck_lp;
    float mallet_phase;
    float mallet_inc;
    float mallet_amp;

    /* String / Sympathetic damping & DC states */
    float fir_z1_a, fir_z2_a, lp_a, dc_x_a, dc_y_a;
    float fir_z1_b, fir_z2_b, lp_b, dc_x_b, dc_y_b;
    float ap_state;
    float bridge_curve;
    float lfo_phase;

    /* Modal Membrane resonator bank */
    AetherSvf modes[AETHER_RINGS_MAX_MODES];
    float mode_amp[AETHER_RINGS_MAX_MODES];
    float mode_gain[AETHER_RINGS_MAX_MODES];

    /* Voice state & auto-sleep */
    float midi_note;
    float smooth_note;
    float velocity;
    float pressure;
    uint8_t active;
    uint16_t idle_blocks;
} AetherRingsVoice;

typedef struct {
    AetherRingsParams params;
    AetherRingsVoice voice[AETHER_RINGS_MAX_POLY];
    uint8_t next_voice;
    uint8_t max_modes_cap;     /* Single-core fallback cap (default 20) */
    AetherRng rng;
    float scratch_exc[AETHER_MAX_BLOCK];
} AetherRings;

void aether_rings_init(AetherRings *r, uint32_t seed, AetherRingsModel default_model);
void aether_rings_set_max_modes(AetherRings *r, uint8_t cap);
void aether_rings_note_on(AetherRings *r, float midi_note, float velocity);
void aether_rings_note_off(AetherRings *r);
void aether_rings_set_pressure(AetherRings *r, float pressure);

/* Renders stereo block (with optional real-time LFO parameter offsets clamped cleanly) */
void aether_rings_render_mod(AetherRings *r,
                             float *out_l,
                             float *out_r,
                             size_t n,
                             float mod_struct,
                             float mod_bright,
                             float mod_damp,
                             float mod_pos);

void aether_rings_render(AetherRings *r, float *out_l, float *out_r, size_t n);

#endif /* AETHER_RINGS_H */
