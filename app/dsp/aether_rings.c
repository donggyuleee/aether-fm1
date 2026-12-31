/* SPDX-License-Identifier: MIT
 * AETHER-1 — Mutable Instruments Rings-Inspired 4-Voice Polyphonic Resonator */
#include "aether_rings.h"

static inline float rings_delay_read_hermite(const float *buf, uint32_t ptr, float d) {
    const uint32_t mask = AETHER_RINGS_DELAY_LEN - 1u;
    int32_t id = (int32_t)d;
    float frac = d - (float)id;
    uint32_t i0 = (ptr - (uint32_t)id) & mask;
    uint32_t im1 = (i0 + 1u) & mask;
    uint32_t i1 = (i0 - 1u) & mask;
    uint32_t i2 = (i0 - 2u) & mask;
    float xm1 = buf[im1], x0 = buf[i0], x1 = buf[i1], x2 = buf[i2];
    float c = (x1 - xm1) * 0.5f;
    float v = x0 - x1;
    float w = c + v;
    float a = w + v + (x2 - x0) * 0.5f;
    float b_neg = w + a;
    return (((a * frac - b_neg) * frac + c) * frac + x0);
}

static inline float rings_delay_read_lin(const float *buf, uint32_t ptr, float d, uint32_t mask) {
    int32_t id = (int32_t)d;
    float frac = d - (float)id;
    uint32_t i0 = (ptr - (uint32_t)id) & mask;
    uint32_t i1 = (i0 - 1u) & mask;
    return aether_lerpf(buf[i0], buf[i1], frac);
}

static void rings_voice_reset(AetherRingsVoice *v) {
    aether_memset(v, 0u, sizeof(*v));
    for (uint32_t i = 0; i < AETHER_RINGS_MAX_MODES; ++i) {
        aether_svf_init(&v->modes[i]);
    }
    v->midi_note = 60.0f;
    v->smooth_note = 60.0f;
}

void aether_rings_init(AetherRings *r, uint32_t seed, AetherRingsModel default_model) {
    aether_memset(r, 0u, sizeof(*r));
    aether_rng_seed(&r->rng, seed);
    r->max_modes_cap = AETHER_RINGS_MAX_MODES;

    r->params.model = default_model;
    r->params.polyphony = 4u;
    r->params.transpose = 0;
    r->params.structure = 0.35f;
    r->params.brightness = 0.48f;
    r->params.damping = 0.72f;
    r->params.position = 0.35f;
    r->params.exciter_tone = 0.42f;
    r->params.detune = 0.25f;

    for (uint32_t i = 0; i < AETHER_RINGS_MAX_POLY; ++i) {
        rings_voice_reset(&r->voice[i]);
        r->voice[i].lfo_phase = 0.23f * (float)i;
    }
}

void aether_rings_set_max_modes(AetherRings *r, uint8_t cap) {
    if (cap < 6u) cap = 6u;
    if (cap > AETHER_RINGS_MAX_MODES) cap = AETHER_RINGS_MAX_MODES;
    r->max_modes_cap = cap;
}

void aether_rings_note_on(AetherRings *r, float midi_note, float velocity) {
    uint8_t poly = r->params.polyphony;
    if (poly < 1u) poly = 1u;
    if (poly > AETHER_RINGS_MAX_POLY) poly = AETHER_RINGS_MAX_POLY;

    uint8_t idx = r->next_voice % poly;
    r->next_voice = (uint8_t)((idx + 1u) % poly);

    AetherRingsVoice *v = &r->voice[idx];
    float note = aether_clampf(midi_note + (float)r->params.transpose, 31.0f, 96.0f);
    float vel = aether_clampf(velocity, 0.10f, 1.0f);
    float f_norm = aether_clampf(aether_midi_to_hz(note) / AETHER_DSP_RATE, 0.0020f, 0.36f);

    /* Snap pitch immediately on newly woken voice; gentle glide if re-striking mono */
    if (!v->active || poly > 1u) {
        v->smooth_note = note;
    }
    v->midi_note = note;
    v->velocity = vel;
    v->active = 1u;
    v->idle_blocks = 0u;

    /* Rings Plucker excitation (comb-shaped filtered noise burst + warm felt mallet pulse) */
    float pos = aether_clampf(r->params.position, 0.04f, 0.96f);
    float comb_p = (1.0f / f_norm) * (pos * 0.85f + 0.08f);
    uint32_t rem = (uint32_t)comb_p;
    if (rem < 12u) rem = 12u;
    if (rem > 140u) rem = 140u;
    while (comb_p >= (float)(AETHER_RINGS_PLUCK_LEN - 2u)) {
        comb_p *= 0.5f;
    }
    v->pluck_rem = rem;
    v->pluck_delay = aether_clampf(comb_p, 2.0f, (float)(AETHER_RINGS_PLUCK_LEN - 3u));
    v->pluck_gain = (1.0f - pos) * 0.68f;

    /* Warm felt mallet cosine bump (especially lush on Membrane / Modal) */
    float tone = aether_clampf(r->params.exciter_tone, 0.0f, 1.0f);
    float mallet_ms = 5.5f - tone * 3.8f; /* 5.5ms soft felt -> 1.7ms crisp mallet */
    v->mallet_phase = 0.0f;
    v->mallet_inc = 1.0f / (mallet_ms * 0.001f * AETHER_DSP_RATE);
    v->mallet_amp = vel * (0.60f - tone * 0.25f);
}

void aether_rings_note_off(AetherRings *r) {
    /* Rings is a natural-decay physical resonator: releasing a key lets the tail ring out! */
    for (uint32_t i = 0; i < AETHER_RINGS_MAX_POLY; ++i) {
        r->voice[i].pressure = 0.0f;
    }
}

void aether_rings_set_pressure(AetherRings *r, float pressure) {
    float p = aether_clampf(pressure, 0.0f, 1.0f);
    uint8_t poly = r->params.polyphony < 1u ? 1u : r->params.polyphony;
    uint8_t last = (uint8_t)((r->next_voice + poly - 1u) % poly);
    r->voice[last].pressure = p;
}

/* Generate clean, warm Rings exciter signal for one voice into exc[] */
static void rings_gen_exciter(AetherRings *r,
                              AetherRingsVoice *v,
                              float *exc,
                              size_t n,
                              float brightness,
                              float exciter_tone) {
    const uint32_t pmask = AETHER_RINGS_PLUCK_LEN - 1u;
    float lp_c = aether_clampf(0.06f + brightness * 0.42f + exciter_tone * 0.30f, 0.05f, 0.85f);
    float p_gain = v->pluck_gain;
    float p_del = v->pluck_delay;
    float vel_scale = v->velocity * (0.16f + exciter_tone * 0.22f);
    float sustain_air = v->pressure * 0.045f; /* Subtle touch-bow/air sustain when holding key pressure */

    for (size_t i = 0; i < n; ++i) {
        float x = 0.0f;
        if (v->pluck_rem > 0u) {
            x = aether_rng_bipolar(&r->rng) * vel_scale;
            v->pluck_rem--;
        } else if (sustain_air > 0.001f) {
            x = aether_rng_bipolar(&r->rng) * sustain_air;
        }

        float comb = x + p_gain * rings_delay_read_lin(v->pluck_buf, v->pluck_ptr, p_del, pmask);
        v->pluck_buf[v->pluck_ptr] = comb;
        v->pluck_ptr = (v->pluck_ptr + 1u) & pmask;

        /* Warm 1-pole lowpass removes digital fizz */
        v->pluck_lp += lp_c * (comb - v->pluck_lp);

        /* Add soft rounded cosine felt-mallet impulse */
        float m = 0.0f;
        if (v->mallet_phase < 1.0f) {
            float w = 0.5f - 0.5f * aether_cos_turn(v->mallet_phase);
            m = w * v->mallet_amp;
            v->mallet_phase += v->mallet_inc;
        }

        exc[i] = v->pluck_lp + m;
    }
}

/* Model 0: Rings Karplus-Strong String with Dispersion & Curved Bridge */
static float rings_voice_string(AetherRings *r,
                                AetherRingsVoice *v,
                                const float *exc,
                                float *out_l,
                                float *out_r,
                                size_t n,
                                float structure,
                                float brightness,
                                float damping,
                                float position,
                                float detune,
                                uint32_t v_idx) {
    (void)r;
    /* Subtle slow per-voice warmth detune */
    v->lfo_phase += 0.00018f * (float)n * (1.0f + 0.21f * (float)v_idx);
    if (v->lfo_phase >= 1.0f) v->lfo_phase -= 1.0f;
    float vibr = aether_sin_turn(v->lfo_phase) * detune * 0.07f;

    v->smooth_note += (v->midi_note - v->smooth_note) * 0.35f;
    float hz = aether_midi_to_hz(v->smooth_note + vibr);
    float delay = aether_clampf(AETHER_DSP_RATE / hz, 6.0f, (float)(AETHER_RINGS_DELAY_LEN - 6));

    /* Rings dispersion & curved bridge mapping from structure (0..1 -> -0.8..+0.95) */
    float disp = (structure - 0.42f) * 1.55f;
    float stretch_pt = disp > 0.0f ? aether_clampf(disp * (2.0f - disp) * 0.46f, 0.0f, 0.46f) : 0.0f;
    float ap_gain = -0.62f * disp / (0.14f + aether_fabsf(disp));
    float bridge_amt = disp < 0.0f ? (-disp) * (-disp) * 0.028f : 0.0f;

    /* Wide musical RT60 damping: 5% = dry pizzicato pluck -> 98% = endless harp sustain */
    float d_sqrt = aether_clampf(damping, 0.02f, 0.99f);
    float d_curve = 1.0f - (1.0f - d_sqrt) * (1.0f - d_sqrt) * (1.0f - d_sqrt);
    float fb = aether_clampf(0.840f + d_curve * 0.1592f, 0.840f, 0.9992f);
    float br = aether_clampf(brightness * brightness, 0.01f, 0.96f);
    float fir_b0 = fb * (0.20f + 0.72f * br);
    float fir_b1 = fb * (0.80f - 0.72f * br) * 0.5f;
    float lp_c = aether_clampf(0.04f + 0.88f * brightness * (0.35f + 0.65f * damping), 0.04f, 0.94f);
    float comb_d = aether_clampf(delay * (0.06f + 0.44f * position), 3.0f, delay - 2.0f);

    const uint32_t mask = AETHER_RINGS_DELAY_LEN - 1u;
    float pk = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float eff_delay = delay * (1.0f - v->bridge_curve * bridge_amt) - 1.5f;
        eff_delay = aether_clampf(eff_delay, 4.0f, (float)(AETHER_RINGS_DELAY_LEN - 5));

        float s;
        float ap_d = eff_delay * stretch_pt;
        float main_d = eff_delay - ap_d;
        if (ap_d >= 4.0f && main_d >= 4.0f) {
            float m = rings_delay_read_hermite(v->delay_a, v->ptr_a, main_d);
            /* Allpass dispersion delay in delay_b */
            float ap_tap = rings_delay_read_lin(v->delay_b, v->ptr_b, ap_d, mask);
            float ap_in = m - ap_gain * ap_tap;
            v->delay_b[v->ptr_b] = ap_in;
            v->ptr_b = (v->ptr_b + 1u) & mask;
            s = ap_tap + ap_gain * ap_in;
        } else {
            s = rings_delay_read_hermite(v->delay_a, v->ptr_a, eff_delay);
        }

        /* Curved bridge subtle warmth (sitar/acoustic body) */
        float bv = aether_fabsf(s) - 0.03f;
        if (bv > 0.0f) {
            v->bridge_curve = aether_clampf(bv * (s > 0.0f ? 1.0f : -1.3f), -0.6f, 0.6f);
        } else {
            v->bridge_curve *= 0.92f;
        }

        /* Inject exciter */
        s += exc[i] * 1.15f;

        /* 3-tap symmetric FIR damping + warm 1-pole LP + DC blocker */
        float fir = fir_b0 * v->fir_z1_a + fir_b1 * (s + v->fir_z2_a);
        v->fir_z2_a = v->fir_z1_a;
        v->fir_z1_a = s;

        v->lp_a += lp_c * (fir - v->lp_a);
        float y = v->lp_a - v->dc_x_a + 0.995f * v->dc_y_a;
        v->dc_x_a = v->lp_a;
        v->dc_y_a = aether_soft_clip(y);

        v->delay_a[v->ptr_a] = v->dc_y_a;
        float aux = rings_delay_read_lin(v->delay_a, v->ptr_a, comb_d, mask);
        v->ptr_a = (v->ptr_a + 1u) & mask;

        float l = v->dc_y_a * 0.78f;
        float rr = (v->dc_y_a * 0.45f + aux * 0.48f);
        out_l[i] += l;
        out_r[i] += rr;
        float a = aether_fabsf(l);
        if (a > pk) pk = a;
    }
    return pk;
}

/* Model 1: Rings Modal Resonator (Membrane / Marimba / Singing Bowl / Plate) */
static float rings_voice_membrane(AetherRings *r,
                                  AetherRingsVoice *v,
                                  const float *exc,
                                  float *out_l,
                                  float *out_r,
                                  size_t n,
                                  float structure,
                                  float brightness,
                                  float damping,
                                  float position,
                                  float detune,
                                  uint32_t v_idx) {
    uint8_t poly = r->params.polyphony < 1u ? 1u : r->params.polyphony;
    /* Authentic Rings mode scaling: 1v -> 20 modes, 2v -> 14 modes, 4v -> 10 modes */
    uint8_t target_modes = (poly == 1u) ? 20u : ((poly == 2u) ? 14u : 10u);
    if (target_modes > r->max_modes_cap) target_modes = r->max_modes_cap;

    v->smooth_note += (v->midi_note - v->smooth_note) * 0.35f;
    float det_semi = ((float)(v_idx & 1u) * 2.0f - 1.0f) * detune * 0.06f;
    float f0 = aether_clampf(aether_midi_to_hz(v->smooth_note + det_semi) / AETHER_DSP_RATE, 0.0020f, 0.25f);

    /* Rings stiffness curve (wide expressive sweep):
     *   structure 0.00..0.32 -> negative stiffness (deep woody tabla / marimba membrane!)
     *   structure 0.32..0.50 -> near-harmonic (singing bowl / kalimba / warm drum!)
     *   structure 0.50..1.00 -> stretched partials (glass plate / gamelan / bell!) */
    float stiffness;
    if (structure < 0.34f) {
        stiffness = (structure - 0.34f) * 0.78f; /* -0.265 .. 0.0 */
    } else {
        float s = (structure - 0.34f) * 1.515f;  /* 0 .. 1 */
        stiffness = s * s * 1.15f;
    }

    /* Wide Q curve: low damping = tight dry drum hit, high damping = huge singing bowl */
    float q_base = 10.0f * aether_exp2f(damping * 8.4f); /* 10 .. 3380 */
    float br = aether_clampf(brightness, 0.01f, 0.96f);
    float q_loss = br * (2.0f - br) * 0.82f + 0.14f;

    AetherCosOsc amp_osc;
    aether_cos_osc_init(&amp_osc, 0.04f + position * 0.45f);

    float harmonic = f0;
    float stretch = 1.0f;
    float q = q_base;
    float rolloff = 1.0f;
    float rolloff_step = 0.52f + 0.44f * br;
    uint8_t active_modes = 0u;

    for (uint8_t m = 0u; m < target_modes; ++m) {
        float pf = harmonic * stretch;
        if (pf >= 0.44f) break;

        float mode_q = aether_clampf(1.5f + pf * q, 1.5f, 420.0f);
        aether_svf_set_fq(&v->modes[m], pf, mode_q);

        /* Exact g-compensated gain so upper partials stay warm & velvety (never piercing!) */
        float g_comp = 0.090f / (0.040f + v->modes[m].g);
        v->mode_amp[m] = aether_cos_osc_next(&amp_osc);
        v->mode_gain[m] = g_comp * rolloff;

        stretch += stiffness;
        stiffness *= (stiffness < 0.0f) ? 0.92f : 0.97f;
        harmonic += f0;
        q *= q_loss;
        rolloff *= rolloff_step;
        active_modes++;
    }

    float pk = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float in = exc[i] * 1.15f;
        float odd = 0.0f;
        float even = 0.0f;
        uint8_t m = 0u;
        while (m + 1u < active_modes) {
            odd  += v->mode_amp[m]      * v->mode_gain[m]      * aether_svf_bp(&v->modes[m], in);
            even += v->mode_amp[m + 1u] * v->mode_gain[m + 1u] * aether_svf_bp(&v->modes[m + 1u], in);
            m += 2u;
        }
        if (m < active_modes) {
            odd += v->mode_amp[m] * v->mode_gain[m] * aether_svf_bp(&v->modes[m], in);
        }
        float l = aether_soft_clip(odd * 0.95f + even * 0.38f);
        float rr = aether_soft_clip(even * 0.95f + odd * 0.38f);
        out_l[i] += l;
        out_r[i] += rr;
        float a = aether_fabsf(l);
        if (a > pk) pk = a;
    }
    return pk;
}

/* Model 2: Rings Sympathetic Strings (2 coupled strings per voice -> 8 resonant strings total!) */
static float rings_voice_sympathetic(AetherRings *r,
                                     AetherRingsVoice *v,
                                     const float *exc,
                                     float *out_l,
                                     float *out_r,
                                     size_t n,
                                     float structure,
                                     float brightness,
                                     float damping,
                                     float position,
                                     float detune,
                                     uint32_t v_idx) {
    (void)r;
    /* Authentic Rings 4-voice sympathetic interval table (controlled by structure!) */
    static const float SYMP_INTERVALS[11] = {
        -12.0f, 0.08f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 10.0f, 11.0f, 12.0f, 19.0f
    };
    uint32_t idx = (uint32_t)(aether_clampf(structure, 0.0f, 0.999f) * 11.0f);
    float interval = SYMP_INTERVALS[idx];

    v->lfo_phase += 0.00014f * (float)n * (1.0f + 0.17f * (float)v_idx);
    if (v->lfo_phase >= 1.0f) v->lfo_phase -= 1.0f;
    float drift = aether_sin_turn(v->lfo_phase) * (0.04f + detune * 0.12f);

    v->smooth_note += (v->midi_note - v->smooth_note) * 0.35f;
    float hz_a = aether_midi_to_hz(v->smooth_note + drift);
    float hz_b = aether_midi_to_hz(aether_clampf(v->smooth_note + interval - drift * 0.8f, 31.0f, 96.0f));
    float del_a = aether_clampf(AETHER_DSP_RATE / hz_a - 1.5f, 4.0f, (float)(AETHER_RINGS_DELAY_LEN - 5));
    float del_b = aether_clampf(AETHER_DSP_RATE / hz_b - 1.5f, 4.0f, (float)(AETHER_RINGS_DELAY_LEN - 5));

    float d_sqrt = aether_clampf(damping, 0.02f, 0.99f);
    float d_curve = 1.0f - (1.0f - d_sqrt) * (1.0f - d_sqrt) * (1.0f - d_sqrt);
    float fb_a = aether_clampf(0.860f + d_curve * 0.1390f, 0.860f, 0.9990f);
    float fb_b = aether_clampf(0.880f + d_curve * 0.1192f, 0.880f, 0.9992f);
    float lp_c = aether_clampf(0.05f + 0.82f * brightness, 0.05f, 0.88f);
    float couple = 0.055f + 0.110f * position;

    const uint32_t mask = AETHER_RINGS_DELAY_LEN - 1u;
    float pk = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        float sa = rings_delay_read_hermite(v->delay_a, v->ptr_a, del_a);
        float sb = rings_delay_read_hermite(v->delay_b, v->ptr_b, del_b);

        /* Primary string excited directly; sympathetic string excited gently by primary + exciter */
        float in_a = sa * fb_a + exc[i] * 0.95f + sb * (couple * 0.25f);
        float in_b = sb * fb_b + exc[i] * 0.30f + sa * couple;

        v->lp_a += lp_c * (in_a - v->lp_a);
        v->lp_b += (lp_c * 0.82f) * (in_b - v->lp_b);

        float ya = v->lp_a - v->dc_x_a + 0.995f * v->dc_y_a;
        v->dc_x_a = v->lp_a;
        v->dc_y_a = aether_soft_clip(ya);

        float yb = v->lp_b - v->dc_x_b + 0.995f * v->dc_y_b;
        v->dc_x_b = v->lp_b;
        v->dc_y_b = aether_soft_clip(yb);

        v->delay_a[v->ptr_a] = v->dc_y_a;
        v->delay_b[v->ptr_b] = v->dc_y_b;
        v->ptr_a = (v->ptr_a + 1u) & mask;
        v->ptr_b = (v->ptr_b + 1u) & mask;

        float l = v->dc_y_a * 0.62f + v->dc_y_b * 0.34f;
        float rr = v->dc_y_a * 0.34f + v->dc_y_b * 0.62f;
        out_l[i] += l;
        out_r[i] += rr;
        float a = aether_fabsf(l) + aether_fabsf(rr);
        if (a > pk) pk = a;
    }
    return pk;
}

void aether_rings_render_mod(AetherRings *r,
                             float *out_l,
                             float *out_r,
                             size_t n,
                             float mod_struct,
                             float mod_bright,
                             float mod_damp,
                             float mod_pos) {
    if (n > AETHER_MAX_BLOCK) n = AETHER_MAX_BLOCK;
    aether_memset(out_l, 0u, n * sizeof(float));
    aether_memset(out_r, 0u, n * sizeof(float));

    uint8_t poly = r->params.polyphony;
    if (poly < 1u) poly = 1u;
    if (poly > AETHER_RINGS_MAX_POLY) poly = AETHER_RINGS_MAX_POLY;

    float structure = aether_clampf(r->params.structure + mod_struct, 0.0f, 1.0f);
    float brightness = aether_clampf(r->params.brightness + mod_bright, 0.0f, 1.0f);
    float damping = aether_clampf(r->params.damping + mod_damp, 0.0f, 1.0f);
    float position = aether_clampf(r->params.position + mod_pos, 0.0f, 1.0f);
    float exc_tone = aether_clampf(r->params.exciter_tone, 0.0f, 1.0f);
    float detune = aether_clampf(r->params.detune, 0.0f, 1.0f);

    for (uint32_t vi = 0u; vi < poly; ++vi) {
        AetherRingsVoice *v = &r->voice[vi];
        if (!v->active) continue;

        rings_gen_exciter(r, v, r->scratch_exc, n, brightness, exc_tone);

        float pk;
        if (r->params.model == RINGS_MODEL_STRING) {
            pk = rings_voice_string(r, v, r->scratch_exc, out_l, out_r, n,
                                    structure, brightness, damping, position, detune, vi);
        } else if (r->params.model == RINGS_MODEL_MEMBRANE) {
            pk = rings_voice_membrane(r, v, r->scratch_exc, out_l, out_r, n,
                                      structure, brightness, damping, position, detune, vi);
        } else {
            pk = rings_voice_sympathetic(r, v, r->scratch_exc, out_l, out_r, n,
                                         structure, brightness, damping, position, detune, vi);
        }

        /* Auto-sleep voice when fully decayed (~0.5s below -80 dB) -> 0 CPU when idle! */
        if (pk < 0.00015f && v->pluck_rem == 0u && v->mallet_phase >= 1.0f && v->pressure < 0.01f) {
            v->idle_blocks++;
            if (v->idle_blocks > 80u) {
                v->active = 0u;
                v->idle_blocks = 0u;
            }
        } else {
            v->idle_blocks = 0u;
        }
    }

    /* Gentle headroom scale so 4-voice chords never clip */
    float norm = (poly == 4u) ? 0.72f : ((poly == 2u) ? 0.85f : 1.0f);
    for (size_t i = 0; i < n; ++i) {
        out_l[i] = aether_soft_clip(out_l[i] * norm);
        out_r[i] = aether_soft_clip(out_r[i] * norm);
    }
}

void aether_rings_render(AetherRings *r, float *out_l, float *out_r, size_t n) {
    aether_rings_render_mod(r, out_l, out_r, n, 0.0f, 0.0f, 0.0f, 0.0f);
}
