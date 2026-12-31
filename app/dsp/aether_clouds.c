/* SPDX-License-Identifier: MIT
 * AETHER-1 Master Bus — Mutable Instruments Clouds-inspired Granular Processor
 * Pure float32 C99 implementation (zero double).
 * Asynchronous Poisson-jittered grain scheduling + smooth overlap-add windows
 * for silky, non-repetitive ambient textures. */
#include "aether_clouds.h"

static inline uint32_t clouds_buf_frames(AetherCloudsQuality q) {
    switch (q) {
    case CLOUDS_QUAL_16B_STEREO: return 32768u;
    case CLOUDS_QUAL_16B_MONO:   return 65536u;
    case CLOUDS_QUAL_8B_STEREO:  return 65536u;
    case CLOUDS_QUAL_8B_MONO:    return 131072u;
    default:                     return 32768u;
    }
}

static inline void clouds_buf_write(AetherClouds *c, uint32_t idx, float l, float r) {
    AetherCloudsQuality q = c->active_quality;
    uint32_t mask = clouds_buf_frames(q) - 1u;
    idx &= mask;
    if (q == CLOUDS_QUAL_16B_STEREO) {
        int16_t *p = (int16_t *)c->buf;
        p[idx * 2u]      = aether_float_to_s16(l);
        p[idx * 2u + 1u] = aether_float_to_s16(r);
    } else if (q == CLOUDS_QUAL_16B_MONO) {
        int16_t *p = (int16_t *)c->buf;
        p[idx] = aether_float_to_s16((l + r) * 0.5f);
    } else if (q == CLOUDS_QUAL_8B_STEREO) {
        c->buf[idx * 2u]      = aether_s16_to_mulaw(aether_float_to_s16(l));
        c->buf[idx * 2u + 1u] = aether_s16_to_mulaw(aether_float_to_s16(r));
    } else {
        c->buf[idx] = aether_s16_to_mulaw(aether_float_to_s16((l + r) * 0.5f));
    }
}

static inline void clouds_buf_read_interp(const AetherClouds *c, uint32_t idx_int, float frac,
                                          float *out_l, float *out_r) {
    AetherCloudsQuality q = c->active_quality;
    uint32_t mask = clouds_buf_frames(q) - 1u;
    uint32_t i0 = idx_int & mask;
    uint32_t i1 = (idx_int + 1u) & mask;
    if (q == CLOUDS_QUAL_16B_STEREO) {
        const int16_t *p = (const int16_t *)c->buf;
        float l0 = aether_s16_to_float(p[i0 * 2u]);
        float r0 = aether_s16_to_float(p[i0 * 2u + 1u]);
        float l1 = aether_s16_to_float(p[i1 * 2u]);
        float r1 = aether_s16_to_float(p[i1 * 2u + 1u]);
        *out_l = l0 + (l1 - l0) * frac;
        *out_r = r0 + (r1 - r0) * frac;
    } else if (q == CLOUDS_QUAL_16B_MONO) {
        const int16_t *p = (const int16_t *)c->buf;
        float s0 = aether_s16_to_float(p[i0]);
        float s1 = aether_s16_to_float(p[i1]);
        float s = s0 + (s1 - s0) * frac;
        *out_l = s;
        *out_r = s;
    } else if (q == CLOUDS_QUAL_8B_STEREO) {
        float l0 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i0 * 2u]));
        float r0 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i0 * 2u + 1u]));
        float l1 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i1 * 2u]));
        float r1 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i1 * 2u + 1u]));
        *out_l = l0 + (l1 - l0) * frac;
        *out_r = r0 + (r1 - r0) * frac;
    } else {
        float s0 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i0]));
        float s1 = aether_s16_to_float(aether_mulaw_to_s16(c->buf[i1]));
        float s = s0 + (s1 - s0) * frac;
        *out_l = s;
        *out_r = s;
    }
}

/* Smooth click-free grain envelope (constant-overlap-add friendly, zero spiky pulsing):
 *   shape ~0.0 -> Smooth Tukey (broad sustain with 22% cosine ramps)
 *   shape ~0.5 -> Classic Raised-Cosine Hanning
 *   shape ~1.0 -> Gentle Soft Sine-Bell (still smooth, never choppy!) */
static inline float clouds_grain_window(float phase, float shape) {
    float hann = 0.5f - 0.5f * aether_cos_turn(phase);
    if (shape < 0.5f) {
        float edge = 0.22f + 0.28f * (shape * 2.0f);
        float tukey = 1.0f;
        if (phase < edge) {
            tukey = 0.5f - 0.5f * aether_cos_turn(phase / (2.0f * edge));
        } else if (phase > 1.0f - edge) {
            tukey = 0.5f - 0.5f * aether_cos_turn((1.0f - phase) / (2.0f * edge));
        }
        return aether_lerpf(tukey, hann, shape * 2.0f);
    }
    /* Soft blend between Hann and Hann^1.4 (never spiky) */
    float soft_bell = hann * (0.45f + 0.55f * hann);
    return aether_lerpf(hann, soft_bell, (shape - 0.5f) * 2.0f);
}

/* Authentic Clouds 4-stage stereo Allpass Diffuser (126,180,269,444 / 151,205,245,405) */
static void clouds_diffuser_process(AetherClouds *c, float *l_buf, float *r_buf, size_t frames, float amount) {
    if (amount < 0.005f) return;
    static const uint32_t kOffL[4] = { 0u, 128u, 312u, 584u };
    static const uint32_t kLenL[4] = { 126u, 180u, 269u, 444u };
    static const uint32_t kOffR[4] = { 1032u, 1188u, 1396u, 1644u };
    static const uint32_t kLenR[4] = { 151u, 205u, 245u, 405u };
    const uint32_t mask = AETHER_CLOUDS_DIFFUSER_LEN - 1u;
    const float kap = 0.625f;

    for (size_t i = 0; i < frames; ++i) {
        c->diff_ptr = (c->diff_ptr - 1u) & mask;
        float xl = l_buf[i];
        float wl = xl;
        for (int s = 0; s < 4; ++s) {
            uint32_t base = c->diff_ptr + kOffL[s];
            float d = c->diff_buf[(base + kLenL[s]) & mask];
            float v = wl + kap * d;
            c->diff_buf[base & mask] = v;
            wl = d - kap * v;
        }
        l_buf[i] = xl + amount * (wl - xl);

        float xr = r_buf[i];
        float wr = xr;
        for (int s = 0; s < 4; ++s) {
            uint32_t base = c->diff_ptr + kOffR[s];
            float d = c->diff_buf[(base + kLenR[s]) & mask];
            float v = wr + kap * d;
            c->diff_buf[base & mask] = v;
            wr = d - kap * v;
        }
        r_buf[i] = xr + amount * (wr - xr);
    }
}

/* Authentic Clouds Dattorro/Griesinger Modulated Reverb (exact Clouds tap lengths) */
static void clouds_reverb_process(AetherClouds *c, float *l_buf, float *r_buf, size_t frames,
                                  float amount, float decay_time, float lp_coeff) {
    if (amount < 0.002f) return;
    enum {
        OFF_AP1   = 0,     LEN_AP1   = 113,
        OFF_AP2   = 114,   LEN_AP2   = 162,
        OFF_AP3   = 277,   LEN_AP3   = 241,
        OFF_AP4   = 519,   LEN_AP4   = 399,
        OFF_D1A   = 919,   LEN_D1A   = 1653,
        OFF_D1B   = 2573,  LEN_D1B   = 2038,
        OFF_DEL1  = 4612,  LEN_DEL1  = 3411,
        OFF_D2A   = 8024,  LEN_D2A   = 1913,
        OFF_D2B   = 9938,  LEN_D2B   = 1663,
        OFF_DEL2  = 11602, LEN_DEL2  = 4780
    };
    const uint32_t mask = AETHER_CLOUDS_REVERB_LEN - 1u;
    const float kap = 0.625f;
    const float krt = aether_clampf(decay_time, 0.25f, 0.96f);
    const float klp = aether_clampf(lp_coeff, 0.14f, 0.72f);
    const float in_gain = 0.26f;

    float lp1 = c->rev_lp1;
    float lp2 = c->rev_lp2;

    for (size_t i = 0; i < frames; ++i) {
        c->rev_ptr = (c->rev_ptr - 1u) & mask;
        c->rev_lfo[0] += 0.42f / AETHER_DSP_RATE;
        if (c->rev_lfo[0] >= 1.0f) c->rev_lfo[0] -= 1.0f;
        c->rev_lfo[1] += 0.27f / AETHER_DSP_RATE;
        if (c->rev_lfo[1] >= 1.0f) c->rev_lfo[1] -= 1.0f;

        uint32_t p = c->rev_ptr;
        float acc = (l_buf[i] + r_buf[i]) * in_gain;

        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_AP1 + LEN_AP1) & mask]);
            float v = acc + kap * d;
            c->rev_buf[(p + OFF_AP1) & mask] = aether_float_to_s16(v);
            acc = d - kap * v;
        }
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_AP2 + LEN_AP2) & mask]);
            float v = acc + kap * d;
            c->rev_buf[(p + OFF_AP2) & mask] = aether_float_to_s16(v);
            acc = d - kap * v;
        }
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_AP3 + LEN_AP3) & mask]);
            float v = acc + kap * d;
            c->rev_buf[(p + OFF_AP3) & mask] = aether_float_to_s16(v);
            acc = d - kap * v;
        }
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_AP4 + LEN_AP4) & mask]);
            float v = acc + kap * d;
            c->rev_buf[(p + OFF_AP4) & mask] = aether_float_to_s16(v);
            acc = d - kap * v;
        }
        float apout = acc;

        float mod2 = 4660.0f + 42.0f * aether_sin_turn(c->rev_lfo[1]);
        uint32_t m2i = (uint32_t)mod2;
        float m2f = mod2 - (float)m2i;
        float del2_s = aether_lerpf(
            aether_s16_to_float(c->rev_buf[(p + OFF_DEL2 + m2i) & mask]),
            aether_s16_to_float(c->rev_buf[(p + OFF_DEL2 + m2i + 1u) & mask]),
            m2f);

        float t1 = apout + del2_s * krt;
        lp1 += klp * (t1 - lp1);
        t1 = lp1;
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_D1A + LEN_D1A) & mask]);
            float v = t1 - kap * d;
            c->rev_buf[(p + OFF_D1A) & mask] = aether_float_to_s16(v);
            t1 = d + kap * v;
        }
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_D1B + LEN_D1B) & mask]);
            float v = t1 + kap * d;
            c->rev_buf[(p + OFF_D1B) & mask] = aether_float_to_s16(v);
            t1 = d - kap * v;
        }
        c->rev_buf[(p + OFF_DEL1) & mask] = aether_float_to_s16(aether_soft_clip(t1));
        float wet_l = t1 * 1.4f;

        float mod1 = 3340.0f + 34.0f * aether_sin_turn(c->rev_lfo[0]);
        uint32_t m1i = (uint32_t)mod1;
        float m1f = mod1 - (float)m1i;
        float del1_s = aether_lerpf(
            aether_s16_to_float(c->rev_buf[(p + OFF_DEL1 + m1i) & mask]),
            aether_s16_to_float(c->rev_buf[(p + OFF_DEL1 + m1i + 1u) & mask]),
            m1f);

        float t2 = apout + del1_s * krt;
        lp2 += klp * (t2 - lp2);
        t2 = lp2;
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_D2A + LEN_D2A) & mask]);
            float v = t2 + kap * d;
            c->rev_buf[(p + OFF_D2A) & mask] = aether_float_to_s16(v);
            t2 = d - kap * v;
        }
        {
            float d = aether_s16_to_float(c->rev_buf[(p + OFF_D2B + LEN_D2B) & mask]);
            float v = t2 - kap * d;
            c->rev_buf[(p + OFF_D2B) & mask] = aether_float_to_s16(v);
            t2 = d + kap * v;
        }
        c->rev_buf[(p + OFF_DEL2) & mask] = aether_float_to_s16(aether_soft_clip(t2));
        float wet_r = t2 * 1.4f;

        l_buf[i] += (wet_l - l_buf[i]) * amount;
        r_buf[i] += (wet_r - r_buf[i]) * amount;
    }

    c->rev_lp1 = lp1;
    c->rev_lp2 = lp2;
}

static void clouds_clear_buffer(AetherClouds *c) {
    uint8_t fill = (c->active_quality == CLOUDS_QUAL_8B_STEREO ||
                    c->active_quality == CLOUDS_QUAL_8B_MONO)
        ? aether_s16_to_mulaw(0)
        : 0u;
    aether_memset(c->buf, fill, sizeof(c->buf));
}

void aether_clouds_init(AetherClouds *c, uint32_t seed) {
    aether_memset(c, 0u, sizeof(*c));
    aether_rng_seed(&c->rng, seed);

    c->params.mode = CLOUDS_MODE_GRANULAR;
    c->params.quality = CLOUDS_QUAL_16B_STEREO;
    c->params.position = 0.25f;
    c->params.size = 0.65f;
    c->params.pitch = 0.0f;
    c->params.density = 0.72f;
    c->params.texture = 0.65f;
    c->params.dry_wet = 0.50f;
    c->params.stereo_spread = 0.85f;
    c->params.feedback = 0.34f;
    c->params.reverb = 0.62f;
    c->params.freeze = 0u;

    c->active_quality = c->params.quality;
    clouds_clear_buffer(c);
    c->grain_size_hint = 6400.0f;
    c->next_grain_gap = 640.0f;
    c->gain_norm_smooth = 1.0f;

    for (int ch = 0; ch < 2; ++ch) {
        aether_svf_init(&c->fb_lp[ch]);
        aether_svf_init(&c->fb_hp[ch]);
        aether_svf_set_fq(&c->fb_lp[ch], 0.14f, 0.7f); /* Warm ~4.4 kHz feedback LP */
        aether_svf_set_fq(&c->fb_hp[ch], 0.004f, 0.7f);
    }
}

static void clouds_schedule_grain(AetherClouds *c, AetherGrain *g, int32_t pre_delay,
                                  uint32_t buf_size, uint32_t head) {
    /* Subtle micro-detune (+-8 cents) in stochastic cloud mode for silky, non-phase-locked wash */
    float micro_st = (c->params.density > 0.5f) ? (aether_rng_bipolar(&c->rng) * 0.08f) : 0.0f;
    float pitch_st = aether_clampf(c->params.pitch + micro_st, -24.0f, 24.0f);
    float pitch_ratio = aether_semitones_to_ratio(pitch_st);
    float inv_pitch = 1.0f / (pitch_ratio < 0.125f ? 0.125f : pitch_ratio);

    /* Lush ambient grain sizes: ~30 ms (960) up to ~480 ms (15360) @ 32 kHz */
    float sz = aether_clampf(c->params.size, 0.0f, 1.0f);
    float grain_size = 960.0f * aether_exp2f(sz * 4.0f);

    /* Per-grain organic size jitter (+-28%) breaks periodic repetition completely! */
    if (c->params.density > 0.5f) {
        grain_size *= 0.72f + 0.56f * aether_rng_unit(&c->rng);
    }

    float max_sz = (float)buf_size * 0.35f * (pitch_ratio > 1.0f ? inv_pitch : 1.0f);
    if (grain_size > max_sz) grain_size = max_sz;
    if (grain_size < 128.0f) grain_size = 128.0f;

    float eaten_play = grain_size * pitch_ratio;
    float eaten_rec  = c->params.freeze ? 0.0f : grain_size;
    float avail = (float)buf_size - eaten_play - eaten_rec;
    if (avail < 128.0f) avail = 128.0f;

    float pos = aether_clampf(c->params.position, 0.0f, 1.0f);
    /* Wide organic spray in cloud / freeze mode prevents repetitive looping slices */
    if (c->params.density > 0.5f || c->params.freeze) {
        float spray = c->params.freeze ? 0.28f : (0.14f + 0.16f * c->params.texture);
        pos = aether_clampf(pos + aether_rng_bipolar(&c->rng) * spray, 0.0f, 1.0f);
    }

    int32_t offset = (int32_t)(pos * avail + eaten_play);
    uint32_t start = (head - (uint32_t)offset) & (buf_size - 1u);

    float pan = 0.5f + c->params.stereo_spread * (aether_rng_unit(&c->rng) - 0.5f);
    float gl, gr;
    if (pan < 0.5f) {
        gl = 1.0f;
        gr = 2.0f * pan;
    } else {
        gr = 1.0f;
        gl = 2.0f * (1.0f - pan);
    }

    float win_shape = c->params.texture < 0.75f ? c->params.texture * 1.3333f : 1.0f;

    g->active = 1u;
    g->pre_delay = pre_delay;
    g->start = start;
    g->phase = 0u;
    g->phase_inc = (uint32_t)(pitch_ratio * 65536.0f);
    g->env_phase = 0.0f;
    g->env_inc = 1.0f / grain_size;
    g->window_shape = win_shape;
    g->gain_l = gl;
    g->gain_r = gr;

    c->grain_size_hint = aether_one_pole(c->grain_size_hint, grain_size, 0.15f);
}

static void clouds_process_granular(AetherClouds *c, float *wet_l, float *wet_r, size_t frames) {
    uint32_t buf_size = clouds_buf_frames(c->active_quality);
    float density = aether_clampf(c->params.density, 0.0f, 1.0f);
    int deterministic = (density < 0.5f);
    float overlap = 0.0f;
    if (density >= 0.53f) overlap = (density - 0.53f) * 2.12f;
    else if (density <= 0.47f) overlap = (0.47f - density) * 2.12f;
    overlap = aether_clampf(overlap, 0.08f, 1.0f);

    /* Smooth overlap count from 2..20 concurrent grains */
    float target_grains = 2.0f + 18.0f * (overlap * overlap);
    float mean_gap = c->grain_size_hint / target_grains;
    if (mean_gap < 180.0f) mean_gap = 180.0f;

    uint8_t avail_idx[AETHER_CLOUDS_MAX_GRAINS];
    uint32_t n_avail = 0;
    for (uint32_t g = 0; g < AETHER_CLOUDS_MAX_GRAINS; ++g) {
        if (!c->grains[g].active) {
            avail_idx[n_avail++] = (uint8_t)g;
        }
    }

    /* Asynchronous jittered inter-onset scheduling -> ZERO grain bunching / ZERO repetition! */
    for (size_t t = 0; t < frames; ++t) {
        c->grain_rate_phasor += 1.0f;
        if (c->grain_rate_phasor >= c->next_grain_gap && n_avail > 0u) {
            uint8_t gi = avail_idx[--n_avail];
            uint32_t head_t = c->params.freeze
                ? c->write_head
                : ((c->write_head - (uint32_t)frames + (uint32_t)t) & (buf_size - 1u));
            clouds_schedule_grain(c, &c->grains[gi], (int32_t)t, buf_size, head_t);
            c->grain_rate_phasor = 0.0f;
            if (deterministic) {
                c->next_grain_gap = mean_gap;
            } else {
                /* Wide Poisson-like asynchronous jitter (0.35x .. 1.65x mean_gap) */
                c->next_grain_gap = mean_gap * (0.35f + 1.30f * aether_rng_unit(&c->rng));
            }
        }
    }

    aether_memset(wet_l, 0u, frames * sizeof(float));
    aether_memset(wet_r, 0u, frames * sizeof(float));

    uint32_t active_now = 0u;
    for (uint32_t g = 0; g < AETHER_CLOUDS_MAX_GRAINS; ++g) {
        AetherGrain *gr = &c->grains[g];
        if (!gr->active) continue;
        active_now++;

        for (size_t t = 0; t < frames; ++t) {
            if (gr->pre_delay > 0) {
                gr->pre_delay--;
                continue;
            }
            if (gr->env_phase >= 1.0f) {
                gr->active = 0u;
                break;
            }
            float w = clouds_grain_window(gr->env_phase, gr->window_shape);
            uint32_t pos_int = gr->start + (gr->phase >> 16);
            float frac = (float)(gr->phase & 0xFFFFu) * (1.0f / 65536.0f);
            float sl, sr;
            clouds_buf_read_interp(c, pos_int, frac, &sl, &sr);

            wet_l[t] += sl * w * gr->gain_l;
            wet_r[t] += sr * w * gr->gain_r;

            gr->phase += gr->phase_inc;
            gr->env_phase += gr->env_inc;
        }
    }

    float active_f = (float)active_now;
    c->num_grains_smooth = aether_one_pole(c->num_grains_smooth, active_f, 0.08f);

    float target_norm = c->num_grains_smooth > 1.5f
        ? aether_rsqrtf(c->num_grains_smooth) * 1.15f
        : 1.0f;

    for (size_t t = 0; t < frames; ++t) {
        c->gain_norm_smooth = aether_one_pole(c->gain_norm_smooth, target_norm, 0.01f);
        wet_l[t] *= c->gain_norm_smooth;
        wet_r[t] *= c->gain_norm_smooth;
    }
}

static void clouds_process_looping_delay(AetherClouds *c, float *wet_l, float *wet_r, size_t frames) {
    uint32_t buf_size = clouds_buf_frames(c->active_quality);
    float pitch_ratio = aether_semitones_to_ratio(aether_clampf(c->params.pitch, -24.0f, 24.0f));
    float loop_len = 1024.0f + aether_clampf(c->params.size, 0.02f, 0.95f) * ((float)buf_size * 0.70f);
    float delay_base = 256.0f + aether_clampf(c->params.position, 0.0f, 0.95f) * ((float)buf_size * 0.82f);

    for (size_t t = 0; t < frames; ++t) {
        uint32_t head_t = (c->write_head - (uint32_t)frames + (uint32_t)t) & (buf_size - 1u);
        if (c->params.freeze || c->params.mode == CLOUDS_MODE_STRETCH) {
            c->loop_phase[0] += pitch_ratio;
            if (c->loop_phase[0] >= loop_len) c->loop_phase[0] -= loop_len;
            c->loop_phase[1] = c->loop_phase[0] + loop_len * 0.5f;
            if (c->loop_phase[1] >= loop_len) c->loop_phase[1] -= loop_len;

            float w0 = 0.5f - 0.5f * aether_cos_turn(c->loop_phase[0] / loop_len);
            float w1 = 0.5f - 0.5f * aether_cos_turn(c->loop_phase[1] / loop_len);

            float p0 = (float)head_t - delay_base + c->loop_phase[0];
            float p1 = (float)head_t - delay_base + c->loop_phase[1];
            int32_t i0 = (int32_t)p0;
            int32_t i1 = (int32_t)p1;
            float sl0, sr0, sl1, sr1;
            clouds_buf_read_interp(c, (uint32_t)i0, p0 - (float)i0, &sl0, &sr0);
            clouds_buf_read_interp(c, (uint32_t)i1, p1 - (float)i1, &sl1, &sr1);
            wet_l[t] = sl0 * w0 + sl1 * w1;
            wet_r[t] = sr0 * w0 + sr1 * w1;
        } else {
            c->loop_phase[0] += (pitch_ratio - 1.0f);
            while (c->loop_phase[0] < 0.0f) c->loop_phase[0] += loop_len;
            while (c->loop_phase[0] >= loop_len) c->loop_phase[0] -= loop_len;

            float p0 = (float)head_t - delay_base - c->loop_phase[0];
            int32_t i0 = (int32_t)p0;
            clouds_buf_read_interp(c, (uint32_t)i0, p0 - (float)i0, &wet_l[t], &wet_r[t]);
        }
    }
}

void aether_clouds_process(AetherClouds *c, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, size_t frames) {
    if (frames > AETHER_MAX_BLOCK) frames = AETHER_MAX_BLOCK;

    if (c->params.quality != c->active_quality) {
        c->active_quality = c->params.quality;
        clouds_clear_buffer(c);
        c->write_head = 0u;
        for (uint32_t g = 0; g < AETHER_CLOUDS_MAX_GRAINS; ++g) c->grains[g].active = 0u;
    }

    uint32_t buf_size = clouds_buf_frames(c->active_quality);
    uint32_t mask = buf_size - 1u;

    float fb_amt = aether_clampf(c->params.feedback, 0.0f, 0.90f) * 0.72f;
    if (!c->params.freeze) {
        for (size_t i = 0; i < frames; ++i) {
            float fbl = c->fb_l[i] - aether_svf_lp(&c->fb_hp[0], c->fb_l[i]);
            float fbr = c->fb_r[i] - aether_svf_lp(&c->fb_hp[1], c->fb_r[i]);
            fbl = aether_svf_lp(&c->fb_lp[0], fbl);
            fbr = aether_svf_lp(&c->fb_lp[1], fbr);

            float wl = aether_soft_clip(in_l[i] + fbl * fb_amt);
            float wr = aether_soft_clip(in_r[i] + fbr * fb_amt);
            clouds_buf_write(c, c->write_head, wl, wr);
            c->write_head = (c->write_head + 1u) & mask;
        }
    }

    float *wet_l = c->scratch_wet_l;
    float *wet_r = c->scratch_wet_r;

    if (c->params.mode == CLOUDS_MODE_GRANULAR) {
        clouds_process_granular(c, wet_l, wet_r, frames);
    } else {
        clouds_process_looping_delay(c, wet_l, wet_r, frames);
    }

    /* Warm tape air smoothing on grain output (~5.5 kHz gentle 1-pole) */
    for (size_t i = 0; i < frames; ++i) {
        c->wet_warm_l = aether_one_pole(c->wet_warm_l, wet_l[i], 0.55f);
        c->wet_warm_r = aether_one_pole(c->wet_warm_r, wet_r[i], 0.55f);
        wet_l[i] = c->wet_warm_l;
        wet_r[i] = c->wet_warm_r;
    }

    /* Always apply lush Clouds Allpass Diffusion proportional to Texture for velvety smear */
    float diff_amt = aether_clampf(0.18f + 0.78f * c->params.texture, 0.0f, 0.94f);
    clouds_diffuser_process(c, wet_l, wet_r, frames, diff_amt);

    for (size_t i = 0; i < frames; ++i) {
        c->fb_l[i] = c->params.freeze ? 0.0f : wet_l[i];
        c->fb_r[i] = c->params.freeze ? 0.0f : wet_r[i];
    }

    /* Clouds authentic Dattorro Reverb (warm LP damping) */
    float rev_amt = aether_clampf(c->params.reverb, 0.0f, 1.0f);
    float rev_time = 0.42f + 0.52f * rev_amt;
    float rev_lp = 0.22f + 0.30f * (1.0f - rev_amt * 0.35f);
    clouds_reverb_process(c, wet_l, wet_r, frames, rev_amt * 0.88f, rev_time, rev_lp);

    float dw = aether_clampf(c->params.dry_wet, 0.0f, 1.0f);
    float dry_g = 1.0f - dw * 0.85f;
    float wet_g = dw;
    for (size_t i = 0; i < frames; ++i) {
        out_l[i] = aether_soft_clip(in_l[i] * dry_g + wet_l[i] * wet_g);
        out_r[i] = aether_soft_clip(in_r[i] * dry_g + wet_r[i] * wet_g);
    }
}
