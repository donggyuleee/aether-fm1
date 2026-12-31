/* SPDX-License-Identifier: MIT
 * AETHER-1 Track 1 — Ambient Harmonic / Sub-5th Drone Synthesizer */
#include "aether_drone.h"
#include <string.h>

void aether_drone_init(AetherDrone *d) {
    memset(d, 0, sizeof(*d));
    d->params.algo = DRONE_ALGO_HARMONIC_PAD;
    d->params.midi_note = 45.0f; /* A2 */
    d->params.detune = 0.28f;
    d->params.harmonics = 0.35f;
    d->params.cutoff = 0.42f;
    d->params.drift = 0.45f;
    d->params.stereo_width = 0.7f;
    d->params.hold = 1u;

    d->smooth_freq = aether_midi_to_hz(d->params.midi_note);
    d->smooth_cut = d->params.cutoff;
    d->amp_env = 0.0f;
    d->gate = 0u;
    aether_svf_init(&d->svf_l);
    aether_svf_init(&d->svf_r);
}

void aether_drone_note_on(AetherDrone *d, float midi_note, float velocity) {
    (void)velocity;
    d->params.midi_note = aether_clampf(midi_note, 24.0f, 84.0f);
    d->gate = 1u;
}

void aether_drone_note_off(AetherDrone *d) {
    d->gate = 0u;
}

static inline float drone_wave(AetherDroneAlgo algo, float p, float p_mod, float harm) {
    float s = aether_sin_turn(p);
    switch (algo) {
    case DRONE_ALGO_HARMONIC_PAD: {
        float s2 = aether_sin_turn(p * 2.0f);
        float s3 = aether_sin_turn(p * 3.0f);
        return s * (1.0f - 0.35f * harm) + s2 * (0.35f * harm) + s3 * (0.22f * harm * harm);
    }
    case DRONE_ALGO_FIFTH_ORGAN: {
        float tri = 1.0f - 4.0f * aether_fabsf((p - (float)((int32_t)p)) - 0.5f);
        float fifth = aether_sin_turn(p * 1.5f);
        return aether_lerpf(s, tri, 0.5f * harm) * 0.75f + fifth * (0.45f * harm);
    }
    case DRONE_ALGO_SOFT_FM: {
        float mod = aether_sin_turn(p_mod) * (0.15f + 1.1f * harm * harm);
        return aether_sin_turn(p + mod * 0.25f);
    }
    case DRONE_ALGO_WARM_FOLD:
    default: {
        float drive = 1.0f + 2.5f * harm;
        float x = s * drive;
        /* Soft wavefold */
        return aether_sin_turn(x * 0.25f + 0.25f) * 0.6f + aether_soft_clip(x) * 0.4f;
    }
    }
}

void aether_drone_render(AetherDrone *d, float *out_l, float *out_r, size_t frames) {
    float target_hz = aether_midi_to_hz(d->params.midi_note);
    float target_amp = (d->params.hold || d->gate) ? 1.0f : 0.0f;
    float env_coeff = target_amp > d->amp_env ? 0.00018f : 0.00009f; /* Slow ambient swell/tail */

    float detune_spread = 0.0015f + 0.012f * d->params.detune * d->params.detune;
    float lfo_inc0 = (0.04f + 0.14f * d->params.drift) / AETHER_DSP_RATE;
    float lfo_inc1 = (0.023f + 0.09f * d->params.drift) / AETHER_DSP_RATE;
    float width = aether_clampf(d->params.stereo_width, 0.0f, 1.0f);

    /* Update SVF cutoff once per block with slow LFO modulation */
    float lfo_cut = aether_sin_turn(d->lfo_phase[1]) * 0.14f * d->params.drift;
    d->smooth_cut = aether_one_pole(d->smooth_cut, aether_clampf(d->params.cutoff + lfo_cut, 0.04f, 0.96f), 0.08f);
    float cut_hz = 120.0f * aether_exp2f(d->smooth_cut * 6.4f); /* ~120 Hz .. 10 kHz */
    float f_norm = aether_clampf(cut_hz / AETHER_DSP_RATE, 0.002f, 0.42f);
    aether_svf_set_fq(&d->svf_l, f_norm, 0.85f);
    aether_svf_set_fq(&d->svf_r, f_norm * 1.02f, 0.85f);

    float harm_base = aether_clampf(d->params.harmonics, 0.0f, 1.0f);

    for (size_t i = 0; i < frames; ++i) {
        d->smooth_freq = aether_one_pole(d->smooth_freq, target_hz, 0.0015f);
        d->amp_env = aether_one_pole(d->amp_env, target_amp, env_coeff);

        d->lfo_phase[0] += lfo_inc0;
        if (d->lfo_phase[0] >= 1.0f) d->lfo_phase[0] -= 1.0f;
        d->lfo_phase[1] += lfo_inc1;
        if (d->lfo_phase[1] >= 1.0f) d->lfo_phase[1] -= 1.0f;

        float drift_pitch = 1.0f + aether_sin_turn(d->lfo_phase[0]) * 0.0025f * d->params.drift;
        float harm = aether_clampf(harm_base + aether_sin_turn(d->lfo_phase[1]) * 0.12f * d->params.drift, 0.0f, 1.0f);

        float inc0 = (d->smooth_freq * drift_pitch) / AETHER_DSP_RATE;
        float inc1 = inc0 * (1.0f + detune_spread);
        float inc2 = inc0 * (1.0f - detune_spread * 0.92f);
        float inc3 = inc0 * 0.5f; /* Sub octave anchor */

        for (int k = 0; k < 4; ++k) {
            float inc = (k == 0) ? inc0 : (k == 1 ? inc1 : (k == 2 ? inc2 : inc3));
            d->phase[k] += inc;
            if (d->phase[k] >= 1.0f) d->phase[k] -= 1.0f;
        }

        float v0 = drone_wave(d->params.algo, d->phase[0], d->phase[3], harm);
        float v1 = drone_wave(d->params.algo, d->phase[1], d->phase[0], harm);
        float v2 = drone_wave(d->params.algo, d->phase[2], d->phase[0], harm);
        float sub = aether_sin_turn(d->phase[3]) * 0.45f;

        float mono = (v0 * 0.45f + sub * 0.45f);
        float l = mono + v1 * (0.35f + 0.15f * width) + v2 * (0.35f - 0.15f * width);
        float r = mono + v2 * (0.35f + 0.15f * width) + v1 * (0.35f - 0.15f * width);

        l = aether_svf_lp(&d->svf_l, l) * d->amp_env * 0.42f;
        r = aether_svf_lp(&d->svf_r, r) * d->amp_env * 0.42f;

        out_l[i] = l;
        out_r[i] = r;
    }
}
