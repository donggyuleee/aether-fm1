/* SPDX-License-Identifier: MIT
 * AETHER-1 Track 1 — Ambient Harmonic / Sub-5th Drone Synthesizer */
#ifndef AETHER_DRONE_H
#define AETHER_DRONE_H

#include "aether_math.h"

typedef enum {
    DRONE_ALGO_HARMONIC_PAD = 0,
    DRONE_ALGO_FIFTH_ORGAN,
    DRONE_ALGO_SOFT_FM,
    DRONE_ALGO_WARM_FOLD,
    DRONE_ALGO_COUNT
} AetherDroneAlgo;

typedef struct {
    AetherDroneAlgo algo;
    float midi_note;     /* root MIDI note, e.g. 48.0f (C3) */
    float detune;        /* 0..1 */
    float harmonics;     /* 0..1: overtone / FM index / wavefold */
    float cutoff;        /* 0..1: LP filter cutoff */
    float drift;         /* 0..1: slow organic LFO depth */
    float stereo_width;  /* 0..1 */
    uint8_t hold;        /* 1 = continuous drone */
} AetherDroneParams;

typedef struct {
    AetherDroneParams params;
    float phase[4];      /* root, detune+, detune-, 5th/sub */
    float lfo_phase[2];
    float amp_env;
    float smooth_freq;
    float smooth_cut;
    uint8_t gate;
    AetherSvf svf_l;
    AetherSvf svf_r;
} AetherDrone;

void aether_drone_init(AetherDrone *d);
void aether_drone_note_on(AetherDrone *d, float midi_note, float velocity);
void aether_drone_note_off(AetherDrone *d);
void aether_drone_render(AetherDrone *d, float *out_l, float *out_r, size_t frames);

#endif /* AETHER_DRONE_H */
