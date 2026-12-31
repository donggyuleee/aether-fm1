/* SPDX-License-Identifier: MIT
 * AETHER-1 Tracks 2..4 — Physical Modeling Voice
 * Pure float32 C99 port inspired by Mutable Instruments Elements & Rings (MIT).
 * Tuned for warm, organic acoustic resonance (normalized modal peaks + felt/cello exciters). */
#include "aether_elements.h"

/* Authentic Mutable Instruments Elements stiffness curve:
 *   geometry 0.00..0.25 -> -0.0625..0 (compressed hollow tube/marimba)
 *   geometry 0.25..0.33 -> 0 (pure harmonic string/tube)
 *   geometry 0.33..1.00 -> 0..+0.30 (stiff plate/singing bowl/bell) */
static float elem_stiffness(float geometry) {
    float g = aether_clampf(geometry, 0.0f, 1.0f);
    if (g < 0.25f) {
        return -0.0625f * (1.0f - g * 4.0f);
    }
    if (g < 0.33f) {
        return 0.0f;
    }
    float t = (g - 0.33f) * (1.0f / 0.67f);
    return 0.28f * t * t * (0.4f + 0.6f * t);
}

/* Smooth Elements BowTable nonlinear friction curve */
static inline float elem_bow_table(float x, float velocity) {
    x = 0.12f * velocity - x;
    float bow = x * 5.0f;
    bow = aether_fabsf(bow) + 0.80f;
    bow *= bow;
    bow *= bow;
    bow = 0.22f / bow;
    if (bow < 0.0025f) bow = 0.0025f;
    if (bow > 0.22f)   bow = 0.22f;
    return x * bow;
}

static void string_line_init(AetherStringLine *s) {
    aether_memset(s, 0u, sizeof(*s));
    s->delay_smooth = 145.0f;
    aether_svf_init(&s->damp_svf);
}

/* Hermite 4-point fractional delay read from int16_t ring buffer */
static inline float string_read_hermite(const int16_t *buf, uint16_t mask, uint16_t wptr, float delay) {
    int32_t d_int = (int32_t)delay;
    float frac = delay - (float)d_int;
    uint16_t idx0 = (uint16_t)((wptr - d_int + 1) & mask);
    uint16_t idx1 = (uint16_t)((wptr - d_int) & mask);
    uint16_t idx2 = (uint16_t)((wptr - d_int - 1) & mask);
    uint16_t idx3 = (uint16_t)((wptr - d_int - 2) & mask);

    float xm1 = aether_s16_to_float(buf[idx0]);
    float x0  = aether_s16_to_float(buf[idx1]);
    float x1  = aether_s16_to_float(buf[idx2]);
    float x2  = aether_s16_to_float(buf[idx3]);

    float c = (x1 - xm1) * 0.5f;
    float v = x0 - x1;
    float w = c + v;
    float a = w + v + (x2 - x0) * 0.5f;
    float b_neg = w + a;
    return (((a * frac) - b_neg) * frac + c) * frac + x0;
}

void aether_elements_init(AetherElements *e, uint32_t seed) {
    aether_memset(e, 0u, sizeof(*e));
    aether_rng_seed(&e->rng, seed);

    e->params.model = ELEM_RES_MODAL;
    e->params.exciter_envelope_shape = 0.45f;
    e->params.bow_level = 0.0f;
    e->params.bow_timbre = 0.40f;
    e->params.blow_level = 0.18f;
    e->params.blow_timbre = 0.42f;
    e->params.blow_meta = 0.25f;
    e->params.strike_level = 0.78f;
    e->params.strike_timbre = 0.44f;
    e->params.strike_meta = 0.12f;
    e->params.geometry = 0.30f;
    e->params.brightness = 0.45f;
    e->params.damping = 0.72f;
    e->params.position = 0.35f;
    e->params.stereo_spread = 0.75f;

    e->midi_note = 60.0f;
    e->frequency = 261.6256f / AETHER_DSP_RATE;
    e->strength = 0.75f;
    e->resolution = 16u;
    e->prev_position = e->params.position;
    e->sleeping = 1u; /* Sleep until first note_on! */

    aether_svf_init(&e->blow_svf);
    aether_svf_init(&e->strike_svf);
    aether_svf_init(&e->bow_svf);
    for (size_t i = 0; i < AETHER_MAX_MODES; ++i) {
        aether_svf_init(&e->mode_svf[i]);
    }
    for (size_t i = 0; i < AETHER_BOWED_MODES; ++i) {
        aether_svf_init(&e->bow_svf_mode[i]);
        e->bow_len[i] = 128u;
    }
    for (size_t i = 0; i < AETHER_NUM_SYMP_STRINGS; ++i) {
        string_line_init(&e->strings[i]);
    }
}

void aether_elements_set_resolution(AetherElements *e, uint8_t modes) {
    if (modes < 8u) modes = 8u;
    if (modes > AETHER_MAX_MODES) modes = AETHER_MAX_MODES;
    e->resolution = modes;
}

void aether_elements_note_on(AetherElements *e, float midi_note, float velocity) {
    e->midi_note = aether_clampf(midi_note, 28.0f, 96.0f);
    e->frequency = aether_midi_to_hz(e->midi_note) / AETHER_DSP_RATE;
    e->strength = aether_clampf(velocity, 0.05f, 1.0f);
    e->gate = 1u;
    e->prev_gate = 0u;
    e->sleeping = 0u;
    e->idle_blocks = 0u;
}

void aether_elements_note_off(AetherElements *e) {
    e->gate = 0u;
}

void aether_elements_set_pressure(AetherElements *e, float pressure) {
    if (e->gate) {
        e->strength = aether_clampf(0.25f + 0.75f * pressure, 0.05f, 1.0f);
    }
}

static size_t elem_compute_modal_filters(AetherElements *e, float *mode_amp) {
    e->clock_div++;
    float stiffness = elem_stiffness(e->params.geometry);
    float harmonic = e->frequency;
    float stretch_factor = 1.0f;

    /* Natural acoustic Q scaling (long warm resonance on low/mid, faster natural HF decay) */
    float damp = aether_clampf(e->params.damping, 0.0f, 1.0f);
    float base_q = 28.0f * aether_exp2f(damp * 6.2f); /* ~28 .. 2050 */
    if (base_q > 2400.0f) base_q = 2400.0f;

    float brightness = aether_clampf(e->params.brightness, 0.0f, 1.0f);
    /* Spectral rolloff: keeps fundamental & warm mid partials rich, prevents piercing HF */
    float amp_decay = 0.62f + 0.30f * brightness; /* 0.62 (dark felt) .. 0.92 (bright bell) */
    float q_loss = 0.68f + 0.27f * brightness;
    float cur_amp = 1.0f;
    float q = base_q;

    size_t max_m = e->resolution;
    if (max_m > AETHER_MAX_MODES) max_m = AETHER_MAX_MODES;
    size_t num_modes = 0;

    for (size_t i = 0; i < max_m; ++i) {
        int update = (i < 16u) || ((i & 1u) == (e->clock_div & 1u));
        float pf = harmonic * stretch_factor;
        /* Keep modes comfortably below 11 kHz for warm organic timber */
        if (pf >= 0.36f) {
            pf = 0.36f;
        } else {
            num_modes = i + 1u;
        }
        if (update) {
            float mode_q = 1.5f + q * (0.25f + pf * 4.5f);
            if (mode_q > 2800.0f) mode_q = 2800.0f;
            aether_svf_set_fq(&e->mode_svf[i], pf, mode_q);
            if (i < AETHER_BOWED_MODES) {
                uint32_t period = (uint32_t)(1.0f / (pf < 0.0005f ? 0.0005f : pf));
                while (period >= AETHER_BOW_DELAY_LEN) period >>= 1;
                if (period < 4u) period = 4u;
                e->bow_len[i] = (uint16_t)period;
                aether_svf_set_gq(&e->bow_svf_mode[i], e->mode_svf[i].g, 1.0f + pf * 450.0f);
            }
        }
        /* Compensate SVF impulse gain (~g) so low/mid fundamentals ring rich & full while HF stays velvety */
        float g_comp = 0.08f / (0.035f + e->mode_svf[i].g);
        float hf_atten = pf > 0.10f ? (1.0f / (1.0f + (pf - 0.10f) * 18.0f)) : 1.0f;
        mode_amp[i] = cur_amp * g_comp * hf_atten;

        stretch_factor += stiffness;
        stiffness *= (stiffness < 0.0f) ? 0.93f : 0.98f;
        harmonic += e->frequency;
        q *= q_loss;
        cur_amp *= amp_decay;
    }
    return num_modes;
}

static void elem_render_exciter(
    AetherElements *e,
    float *excite_buf,
    float *bow_strength_buf,
    size_t frames)
{
    int rising = (e->gate && !e->prev_gate);
    e->prev_gate = e->gate;

    /* Warm acoustic exciter filters (no brittle ultrasonic spikes) */
    float blow_f = 0.008f * aether_exp2f(e->params.blow_timbre * 4.0f);   /* ~250 Hz .. 4.1 kHz */
    aether_svf_set_fq(&e->blow_svf, aether_clampf(blow_f, 0.005f, 0.22f),
                      0.75f + 1.8f * e->params.blow_meta);
    float strike_f = 0.009f * aether_exp2f(e->params.strike_timbre * 4.2f); /* ~290 Hz .. 5.2 kHz */
    aether_svf_set_fq(&e->strike_svf, aether_clampf(strike_f, 0.006f, 0.25f), 0.70f);
    float bow_f = 0.007f * aether_exp2f(e->params.bow_timbre * 3.6f);     /* ~220 Hz .. 2.7 kHz */
    aether_svf_set_fq(&e->bow_svf, aether_clampf(bow_f, 0.005f, 0.16f), 0.72f);

    if (rising) {
        if (e->params.strike_meta >= 0.33f && e->params.strike_meta < 0.66f) {
            float p = (e->params.strike_meta - 0.33f) * 3.0f;
            e->plectrum_delay = (uint32_t)(1200.0f * p * p) + 32u;
        } else {
            e->plectrum_delay = 0u;
        }
        e->particle_state = 0.4f + 0.6f * aether_rng_unit(&e->rng);
        e->particle_delay = 0u;
        e->particle_range = 1.0f;
    }

    float contour = e->params.exciter_envelope_shape;
    float atk_coeff = 0.00035f + 0.025f * (1.0f - contour) * (1.0f - contour);
    float rel_coeff = 0.00018f + 0.0035f * (1.0f - contour);

    for (size_t i = 0; i < frames; ++i) {
        float target_env = e->gate ? e->strength : 0.0f;
        e->env_val = aether_one_pole(e->env_val, target_env, e->gate ? atk_coeff : rel_coeff);

        /* 1) Strike Exciter: Warm rounded felt mallet / gentle plectrum / soft particles */
        float strike_sig = 0.0f;
        if (e->params.strike_level > 0.001f) {
            float sm = e->params.strike_meta;
            if (sm < 0.33f) {
                /* Rounded cosine felt mallet contact (~24 samples = 0.75 ms) + subtle wood thump */
                if (rising && i < 24u) {
                    float w = 0.5f - 0.5f * aether_cos_turn((float)i * (1.0f / 24.0f));
                    float tex = 1.0f + 0.22f * aether_rng_bipolar(&e->rng);
                    strike_sig = 1.65f * w * tex * e->strength;
                }
            } else if (sm < 0.66f) {
                /* Soft harp/finger plectrum pluck */
                if (rising && i < 16u) {
                    float w = 0.5f - 0.5f * aether_cos_turn((float)i * (1.0f / 16.0f));
                    strike_sig = -0.30f * w * e->strength;
                } else if (e->plectrum_delay > 0u) {
                    e->plectrum_delay--;
                    if (e->plectrum_delay < 12u) {
                        float w = 0.5f - 0.5f * aether_cos_turn((float)e->plectrum_delay * (1.0f / 12.0f));
                        strike_sig = 1.25f * w * e->strength;
                    }
                }
            } else {
                /* Soft acoustic droplets / chimes */
                if (e->gate) {
                    if (e->particle_delay == 0u) {
                        float step = 1.05f + 0.4f * aether_rng_unit(&e->rng);
                        uint32_t r = aether_rng_u32(&e->rng);
                        if ((r & 3u) == 0u) e->particle_state *= step;
                        else if ((r & 3u) == 1u) e->particle_state /= step;
                        e->particle_state = aether_clampf(e->particle_state, 0.03f, 1.0f);
                        float density = (sm - 0.66f) * 3.0f;
                        e->particle_delay = (uint32_t)(e->particle_state * (0.16f - 0.10f * density) * AETHER_DSP_RATE) + 32u;
                        strike_sig = (0.7f + 0.8f * e->particle_state) * e->strength * e->particle_range;
                        e->particle_range *= 0.92f + 0.075f * density;
                    } else {
                        e->particle_delay--;
                    }
                }
            }
            strike_sig = aether_svf_lp(&e->strike_svf, strike_sig) * e->params.strike_level;
        }

        /* 2) Blow Exciter: Silky resonant breath */
        float blow_sig = 0.0f;
        if (e->params.blow_level > 0.001f) {
            e->blow_meta_lfo += (2.5f + 10.0f * e->params.blow_meta) / AETHER_DSP_RATE;
            if (e->blow_meta_lfo >= 1.0f) e->blow_meta_lfo -= 1.0f;
            float n = aether_rng_bipolar(&e->rng);
            float turb = 0.78f + 0.22f * aether_sin_turn(e->blow_meta_lfo);
            blow_sig = aether_svf_bp_norm(&e->blow_svf, n * turb) * e->env_val * e->params.blow_level * 0.45f;
        }

        /* 3) Bow Exciter: Warm silky rosin friction */
        float bow_vel = e->env_val * e->params.bow_level;
        bow_strength_buf[i] = bow_vel;
        float bow_noise = 0.0f;
        if (bow_vel > 0.001f) {
            float n = aether_rng_bipolar(&e->rng);
            bow_noise = aether_svf_lp(&e->bow_svf, n) * bow_vel * 0.10f;
        }

        excite_buf[i] = strike_sig + blow_sig + bow_noise;
    }
}

static void elem_process_string(
    AetherStringLine *s,
    float freq_norm,
    float dispersion,
    float brightness,
    float damping,
    float position,
    const float *in,
    float *out,
    float *aux,
    size_t frames,
    float gain)
{
    float target_delay = 1.0f / (freq_norm < 0.001f ? 0.001f : freq_norm);
    target_delay = aether_clampf(target_delay, 4.0f, (float)(AETHER_STRING_DELAY_LEN - 6u));

    /* Lush warm sustain without metallic buzz */
    float lf_damp = damping * (2.0f - damping);
    float rt60_samples = 0.10f * aether_exp2f(lf_damp * 7.5f) * AETHER_DSP_RATE;
    float fb_gain = aether_exp2f(-10.0f * target_delay / (rt60_samples + 1.0f));
    fb_gain = aether_clampf(fb_gain, 0.74f, 0.9982f);

    /* Warm acoustic body LP inside the waveguide loop (2x..10x f0, max ~6 kHz) */
    float bright = aether_clampf(brightness, 0.0f, 1.0f);
    float damp_f = aether_clampf(freq_norm * aether_exp2f(1.2f + bright * 2.8f + damping * 0.8f), 0.015f, 0.22f);
    aether_svf_set_fq(&s->damp_svf, damp_f, 0.55f);

    float clamped_pos = 0.5f - 0.85f * aether_fabsf(position - 0.5f);
    float ap_coeff = -0.45f * aether_clampf(dispersion, -0.8f, 0.8f);
    uint16_t mask = AETHER_STRING_DELAY_LEN - 1u;
    uint16_t ap_mask = AETHER_AP_DELAY_LEN - 1u;

    for (size_t i = 0; i < frames; ++i) {
        s->delay_smooth = aether_one_pole(s->delay_smooth, target_delay, 0.02f);
        float d = s->delay_smooth - 1.5f;
        if (d < 4.0f) d = 4.0f;

        float sig = string_read_hermite(s->buf, mask, s->write_ptr, d);

        if (aether_fabsf(ap_coeff) > 0.02f) {
            uint16_t ap_d = (uint16_t)aether_clampf(d * 0.20f, 3.0f, (float)(AETHER_AP_DELAY_LEN - 4u));
            float ap_delayed = aether_s16_to_float(s->ap_buf[(s->ap_ptr - ap_d) & ap_mask]);
            float ap_in = sig - ap_coeff * ap_delayed;
            float ap_out = ap_delayed + ap_coeff * ap_in;
            s->ap_buf[s->ap_ptr] = aether_float_to_s16(aether_soft_clip(ap_in));
            s->ap_ptr = (uint16_t)((s->ap_ptr + 1u) & ap_mask);
            sig = ap_out;
        }

        sig += in[i] * 0.42f;
        /* Two-stage warm damping: gentle 1-pole + SVF LP removes fizz */
        sig = aether_svf_lp(&s->damp_svf, sig) * fb_gain;
        s->lp_state = aether_one_pole(s->lp_state, sig, 0.35f + 0.50f * bright);
        sig = s->lp_state;

        /* DC blocker inside loop */
        float y = sig - s->dc_x1 + 0.995f * s->dc_y1;
        s->dc_x1 = sig;
        s->dc_y1 = y;
        sig = aether_soft_clip(y);

        s->buf[s->write_ptr] = aether_float_to_s16(sig);
        float comb = string_read_hermite(s->buf, mask, s->write_ptr, aether_clampf(d * clamped_pos, 2.0f, d));
        s->write_ptr = (uint16_t)((s->write_ptr + 1u) & mask);

        out[i] += sig * gain;
        aux[i] += (comb - sig * 0.5f) * gain;
    }
}

void aether_elements_render(AetherElements *e, float *out_l, float *out_r, size_t frames) {
    if (frames > AETHER_MAX_BLOCK) frames = AETHER_MAX_BLOCK;

    /* Idle auto-sleep: save 100% CPU on inactive Elements tracks! */
    if (e->sleeping && !e->gate) {
        aether_memset(out_l, 0u, frames * sizeof(float));
        aether_memset(out_r, 0u, frames * sizeof(float));
        return;
    }

    float *excite_buf       = e->scratch_excite;
    float *bow_strength_buf = e->scratch_bow_str;
    float *center_buf       = e->scratch_center;
    float *sides_buf        = e->scratch_sides;
    float *mode_amp         = e->scratch_mode_amp;

    elem_render_exciter(e, excite_buf, bow_strength_buf, frames);

    if (e->params.model == ELEM_RES_MODAL) {
        size_t num_modes = elem_compute_modal_filters(e, mode_amp);
        size_t num_bowed = num_modes < AETHER_BOWED_MODES ? num_modes : AETHER_BOWED_MODES;
        const uint16_t bow_mask = AETHER_BOW_DELAY_LEN - 1u;

        /* Hoist Cosine pickup weights OUTSIDE the per-sample loop (massive pi32v2 speedup!) */
        e->stereo_lfo_phase += (0.35f * (float)frames) / AETHER_DSP_RATE;
        if (e->stereo_lfo_phase >= 1.0f) e->stereo_lfo_phase -= 1.0f;
        e->prev_position = aether_one_pole(e->prev_position, e->params.position, 0.25f);
        float lfo = e->stereo_lfo_phase > 0.5f ? (1.0f - e->stereo_lfo_phase) : e->stereo_lfo_phase;

        AetherCosOsc amp_c, amp_s;
        aether_cos_osc_init(&amp_c, e->prev_position * 0.45f);
        aether_cos_osc_init(&amp_s, (0.12f + lfo * 0.32f));
        aether_cos_osc_start(&amp_c);
        aether_cos_osc_start(&amp_s);
        float *wc = e->scratch_wc;
        float *ws = e->scratch_ws;
        for (size_t m = 0; m < num_modes; ++m) {
            wc[m] = mode_amp[m] * aether_cos_osc_next(&amp_c);
            ws[m] = mode_amp[m] * aether_cos_osc_next(&amp_s);
        }

        int use_bow = (e->params.bow_level > 0.005f || aether_fabsf(e->bow_signal) > 1e-4f);
        for (size_t i = 0; i < frames; ++i) {
            float input = excite_buf[i] * 0.22f;
            float sum_c = 0.0f;
            float sum_s = 0.0f;

            for (size_t m = 0; m < num_modes; ++m) {
                float s = aether_svf_bp(&e->mode_svf[m], input);
                sum_c += s * wc[m];
                sum_s += s * ws[m];
            }

            if (use_bow) {
                float bow_accum = 0.0f;
                float b_in = input * 0.35f + e->bow_signal;
                for (size_t b = 0; b < num_bowed; ++b) {
                    uint16_t rptr = (uint16_t)((e->bow_ptr[b] - e->bow_len[b]) & bow_mask);
                    float d_s = 0.985f * aether_s16_to_float(e->bow_delay[b][rptr]);
                    bow_accum += d_s;
                    float filt = aether_svf_bp_norm(&e->bow_svf_mode[b], b_in + d_s);
                    e->bow_delay[b][e->bow_ptr[b]] = aether_float_to_s16(aether_soft_clip(filt));
                    e->bow_ptr[b] = (uint16_t)((e->bow_ptr[b] + 1u) & bow_mask);
                    sum_c += filt * wc[b] * 1.35f;
                }
                e->bow_signal = elem_bow_table(bow_accum, bow_strength_buf[i]);
            }

            center_buf[i] = sum_c * 0.85f;
            sides_buf[i] = (sum_s - sum_c) * 0.75f;
        }
    } else if (e->params.model == ELEM_RES_STRING) {
        aether_memset(center_buf, 0u, frames * sizeof(float));
        aether_memset(sides_buf, 0u, frames * sizeof(float));
        float disp = (e->params.geometry - 0.35f) * 0.85f;
        /* Warm smooth bowed cello excitation (filtered through bow_svf, no raw buzz) */
        for (size_t i = 0; i < frames; ++i) {
            if (bow_strength_buf[i] > 0.001f) {
                float bow_exc = elem_bow_table(e->bow_signal * 0.65f, bow_strength_buf[i]);
                excite_buf[i] += aether_svf_lp(&e->bow_svf, bow_exc) * 1.8f;
            }
        }
        elem_process_string(&e->strings[0], e->frequency, disp,
                            e->params.brightness, e->params.damping, e->params.position,
                            excite_buf, center_buf, sides_buf, frames, 1.15f);
        e->bow_signal = aether_one_pole(e->bow_signal, center_buf[frames - 1u], 0.35f);
    } else {
        /* SYMPATHETIC: 3 warm harmonic strings */
        aether_memset(center_buf, 0u, frames * sizeof(float));
        aether_memset(sides_buf, 0u, frames * sizeof(float));
        static const float kIntervals[5][2] = {
            { 1.4983f, 2.0000f }, /* Fifth + Octave */
            { 1.3348f, 2.0000f }, /* Fourth + Octave */
            { 1.1892f, 1.4983f }, /* Minor Triad */
            { 1.2599f, 1.4983f }, /* Major Triad */
            { 1.4983f, 2.2449f }, /* 5th + 9th Lydian */
        };
        int ci = (int)(e->params.geometry * 4.99f);
        if (ci < 0) ci = 0;
        if (ci > 4) ci = 4;

        elem_process_string(&e->strings[0], e->frequency, 0.05f,
                            e->params.brightness, e->params.damping, e->params.position,
                            excite_buf, center_buf, sides_buf, frames, 0.72f);
        elem_process_string(&e->strings[1], e->frequency * kIntervals[ci][0], 0.06f,
                            e->params.brightness * 0.85f, e->params.damping, 1.0f - e->params.position,
                            excite_buf, center_buf, sides_buf, frames, 0.44f);
        elem_process_string(&e->strings[2], e->frequency * kIntervals[ci][1], 0.08f,
                            e->params.brightness * 0.75f, e->params.damping, 0.5f,
                            excite_buf, center_buf, sides_buf, frames, 0.32f);
    }

    float spread = aether_clampf(e->params.stereo_spread, 0.0f, 1.0f);
    float blk_peak = 0.0f;
    for (size_t i = 0; i < frames; ++i) {
        float c = center_buf[i];
        float dc_y = c - e->out_dc_x + 0.995f * e->out_dc_y;
        e->out_dc_x = c;
        e->out_dc_y = dc_y;

        float side = sides_buf[i] * spread * 0.60f;
        float ol = aether_soft_clip((dc_y + side) * 0.78f);
        float or_ = aether_soft_clip((dc_y - side) * 0.78f);
        out_l[i] = ol;
        out_r[i] = or_;
        float a = aether_fabsf(ol) > aether_fabsf(or_) ? aether_fabsf(ol) : aether_fabsf(or_);
        if (a > blk_peak) blk_peak = a;
    }

    if (!e->gate && blk_peak < 0.00015f) {
        if (++e->idle_blocks >= 24u) e->sleeping = 1u;
    } else {
        e->idle_blocks = 0u;
    }
}
