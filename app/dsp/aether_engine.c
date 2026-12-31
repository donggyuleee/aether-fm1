/* SPDX-License-Identifier: MIT
 * AETHER-1 — Top-level 4-Track (Drone + 3x 4-Voice Poly Rings) + Master Filter/Delay/Clouds + 2-Slot LFO Engine */
#include "aether_engine.h"

void aether_engine_init(AetherEngine *eng) {
    aether_memset(eng, 0u, sizeof(*eng));

    aether_drone_init(&eng->drone);
    aether_rings_init(&eng->rings[0], 0x1101A37Eu, RINGS_MODEL_STRING);
    aether_rings_init(&eng->rings[1], 0x2202B48Fu, RINGS_MODEL_MEMBRANE);
    aether_rings_init(&eng->rings[2], 0x3303C590u, RINGS_MODEL_SYMPATHETIC);
    aether_clouds_init(&eng->clouds,  0x4404D6A1u);
    aether_rng_seed(&eng->lfo_rng,    0x5505E7B2u);

    aether_svf_init(&eng->master_svf_l);
    aether_svf_init(&eng->master_svf_r);

    aether_engine_load_base(eng);
}

void aether_engine_load_base(AetherEngine *eng) {
    /* Clean single Base Setup:
     *   TR1: Warm Harmonic Drone
     *   TR2: Rings String (4-voice poly)
     *   TR3: Rings Membrane / Modal (4-voice poly, warm woody/bowl)
     *   TR4: Rings Sympathetic Strings (4-voice poly, open 5th/octave shimmer) */
    eng->mix[0] = (AetherTrackMix){ 0.48f,  0.00f, 0.22f, 0.60f, 0u };
    eng->mix[1] = (AetherTrackMix){ 0.86f, -0.35f, 0.50f, 0.88f, 0u };
    eng->mix[2] = (AetherTrackMix){ 0.82f,  0.35f, 0.48f, 0.85f, 0u };
    eng->mix[3] = (AetherTrackMix){ 0.84f,  0.00f, 0.58f, 0.92f, 0u };

    eng->master.filter_cutoff  = 0.74f;
    eng->master.filter_reso    = 0.10f;
    eng->master.filter_morph   = 0.00f;
    eng->master.delay_time     = 0.72f;
    eng->master.delay_feedback = 0.44f;
    eng->master.delay_tone     = 0.40f;
    eng->master.delay_mix      = 0.30f;
    eng->master.master_gain    = 0.92f;

    /* Track 1: Warm Ambient Drone */
    eng->drone.params.algo = DRONE_ALGO_HARMONIC_PAD;
    eng->drone.params.midi_note = 45.0f; /* A2 */
    eng->drone.params.detune = 0.28f;
    eng->drone.params.harmonics = 0.32f;
    eng->drone.params.cutoff = 0.38f;
    eng->drone.params.drift = 0.50f;
    eng->drone.params.stereo_width = 0.82f;
    eng->drone.params.hold = 1u;

    /* Track 2: Rings STRING (Plucked Acoustic / Harp Waveguide, 4-voice poly) */
    eng->rings[0].params.model = RINGS_MODEL_STRING;
    eng->rings[0].params.polyphony = 4u;
    eng->rings[0].params.transpose = 0;
    eng->rings[0].params.structure = 0.45f;   /* Gentle harp dispersion */
    eng->rings[0].params.brightness = 0.50f;
    eng->rings[0].params.damping = 0.76f;
    eng->rings[0].params.position = 0.34f;
    eng->rings[0].params.exciter_tone = 0.46f;
    eng->rings[0].params.detune = 0.24f;

    /* Track 3: Rings MEMBRANE (Warm Wooden Marimba / Membrane / Singing Bowl, 4-voice poly) */
    eng->rings[1].params.model = RINGS_MODEL_MEMBRANE;
    eng->rings[1].params.polyphony = 4u;
    eng->rings[1].params.transpose = 0;
    eng->rings[1].params.structure = 0.28f;   /* Warm round membrane/marimba (zero harshness) */
    eng->rings[1].params.brightness = 0.44f;
    eng->rings[1].params.damping = 0.72f;
    eng->rings[1].params.position = 0.36f;
    eng->rings[1].params.exciter_tone = 0.26f; /* Soft felt mallet */
    eng->rings[1].params.detune = 0.20f;

    /* Track 4: Rings SYMPATHETIC (Coupled 8-String Chord Shimmer, 4-voice poly, -1 OCTAVE default!) */
    eng->rings[2].params.model = RINGS_MODEL_SYMPATHETIC;
    eng->rings[2].params.polyphony = 4u;
    eng->rings[2].params.transpose = -12;     /* Default one octave down (-12st) */
    eng->rings[2].params.structure = 0.60f;   /* Pure 5th sympathetic resonance */
    eng->rings[2].params.brightness = 0.48f;
    eng->rings[2].params.damping = 0.80f;
    eng->rings[2].params.position = 0.42f;
    eng->rings[2].params.exciter_tone = 0.40f;
    eng->rings[2].params.detune = 0.32f;

    /* Master Clouds: Silky Unison Velvet Cloud + Wide Diffuser + Warm Dattorro Reverb */
    eng->clouds.params.mode = CLOUDS_MODE_GRANULAR;
    eng->clouds.params.quality = CLOUDS_QUAL_16B_STEREO;
    eng->clouds.params.position = 0.35f;
    eng->clouds.params.size = 0.72f;
    eng->clouds.params.pitch = 0.0f;
    eng->clouds.params.density = 0.76f;
    eng->clouds.params.texture = 0.70f;
    eng->clouds.params.dry_wet = 0.48f;
    eng->clouds.params.stereo_spread = 0.88f;
    eng->clouds.params.feedback = 0.34f;
    eng->clouds.params.reverb = 0.68f;
    eng->clouds.params.freeze = 0u;

    /* 4 Assignable LFOs (LFO 1 & 2 gently breathing, LFO 3 & 4 pre-routed ready to dial in!) */
    eng->lfo[0].rate = 0.24f;
    eng->lfo[0].shape = LFO_SHAPE_SMOOTH;
    eng->lfo[0].depth = 0.25f;
    eng->lfo[0].target_track = LFO_TRK_TR2;
    eng->lfo[0].target_param = 1u; /* TR2 STRING -> BRIGHT */

    eng->lfo[1].rate = 0.14f;
    eng->lfo[1].shape = LFO_SHAPE_SINE;
    eng->lfo[1].depth = 0.22f;
    eng->lfo[1].target_track = LFO_TRK_MASTER;
    eng->lfo[1].target_param = 1u; /* MASTER -> CLD POS */

    eng->lfo[2].rate = 0.20f;
    eng->lfo[2].shape = LFO_SHAPE_TRI;
    eng->lfo[2].depth = 0.00f;     /* Ready on TR3 MEMBRA -> STRUCT */
    eng->lfo[2].target_track = LFO_TRK_TR3;
    eng->lfo[2].target_param = 0u;

    eng->lfo[3].rate = 0.16f;
    eng->lfo[3].shape = LFO_SHAPE_SMOOTH;
    eng->lfo[3].depth = 0.00f;     /* Ready on TR4 SYMPAT -> POS */
    eng->lfo[3].target_track = LFO_TRK_TR4;
    eng->lfo[3].target_param = 3u;

    for (uint32_t i = 0u; i < AETHER_NUM_LFOS; ++i) {
        eng->lfo_state[i].sh_val = 0.0f;
        eng->lfo_state[i].sh_target = aether_rng_bipolar(&eng->lfo_rng);
        eng->lfo_state[i].smooth_val = 0.0f;
    }
}

void aether_engine_set_single_core_fallback(AetherEngine *eng, uint8_t fallback) {
    uint8_t cap = fallback ? 8u : AETHER_RINGS_MAX_MODES;
    for (int i = 0; i < 3; ++i) {
        aether_rings_set_max_modes(&eng->rings[i], cap);
    }
}

void aether_engine_note_on(AetherEngine *eng, uint8_t track, float midi_note, float velocity) {
    if (track == 0u) {
        aether_drone_note_on(&eng->drone, midi_note, velocity);
    } else if (track <= 3u) {
        aether_rings_note_on(&eng->rings[track - 1u], midi_note, velocity);
    }
}

void aether_engine_note_off(AetherEngine *eng, uint8_t track) {
    if (track == 0u) {
        aether_drone_note_off(&eng->drone);
    } else if (track <= 3u) {
        aether_rings_note_off(&eng->rings[track - 1u]);
    }
}

void aether_engine_set_pressure(AetherEngine *eng, uint8_t track, float pressure) {
    if (track >= 1u && track <= 3u) {
        aether_rings_set_pressure(&eng->rings[track - 1u], pressure);
    }
}

void aether_engine_tick_lfos(AetherEngine *eng, size_t dsp_frames) {
    aether_memset(eng->mod_drone, 0u, sizeof(eng->mod_drone));
    aether_memset(eng->mod_rings, 0u, sizeof(eng->mod_rings));
    aether_memset(eng->mod_mix_vol, 0u, sizeof(eng->mod_mix_vol));
    aether_memset(eng->mod_mix_pan, 0u, sizeof(eng->mod_mix_pan));
    aether_memset(eng->mod_master, 0u, sizeof(eng->mod_master));

    float dt = (float)dsp_frames / AETHER_DSP_RATE;
    for (uint32_t i = 0u; i < AETHER_NUM_LFOS; ++i) {
        const AetherLfoParams *lp = &eng->lfo[i];
        AetherLfoState *st = &eng->lfo_state[i];

        /* Exponential rate: 0.04 Hz .. 8.0 Hz */
        float hz = 0.04f * aether_exp2f(aether_clampf(lp->rate, 0.0f, 1.0f) * 7.64f);
        st->phase += hz * dt;
        if (st->phase >= 1.0f) {
            st->phase -= 1.0f;
            /* Seamless handoff: previous target becomes new start (ZERO discontinuity!) */
            st->sh_val = st->sh_target;
            if ((lp->shape % LFO_SHAPE_COUNT) == LFO_SHAPE_DRIFT) {
                /* Organic bounded Brownian random walk */
                float step = aether_rng_bipolar(&eng->lfo_rng) * 0.65f;
                st->sh_target = aether_clampf(st->sh_val * 0.78f + step, -1.0f, 1.0f);
            } else {
                st->sh_target = aether_rng_bipolar(&eng->lfo_rng);
            }
        }

        float raw = 0.0f;
        switch (lp->shape % LFO_SHAPE_COUNT) {
        case LFO_SHAPE_SINE:
            raw = aether_sin_turn(st->phase);
            break;
        case LFO_SHAPE_TRI:
            raw = 4.0f * aether_fabsf(st->phase - 0.5f) - 1.0f;
            break;
        case LFO_SHAPE_SAW:
            raw = 2.0f * st->phase - 1.0f;
            break;
        case LFO_SHAPE_RND:
            raw = st->sh_val;
            break;
        case LFO_SHAPE_SMOOTH: {
            /* C1-continuous cosine ease between random targets + liquid analog slew */
            float u = 0.5f - 0.5f * aether_cos_turn(st->phase * 0.5f);
            float tgt = aether_lerpf(st->sh_val, st->sh_target, u);
            float slew = aether_clampf(hz * dt * 10.0f + 0.08f, 0.08f, 0.65f);
            st->smooth_val += slew * (tgt - st->smooth_val);
            raw = st->smooth_val;
            break;
        }
        default: { /* LFO_SHAPE_DRIFT: ultra-liquid organic wandering random */
            float s = st->phase * st->phase * (3.0f - 2.0f * st->phase);
            float tgt = aether_lerpf(st->sh_val, st->sh_target, s);
            float slew = aether_clampf(hz * dt * 5.0f + 0.04f, 0.04f, 0.40f);
            st->smooth_val += slew * (tgt - st->smooth_val);
            raw = st->smooth_val;
            break;
        }
        }
        st->value = aether_clampf(raw, -1.0f, 1.0f);

        float amt = raw * aether_clampf(lp->depth, 0.0f, 1.0f) * 0.45f;
        uint8_t tt = lp->target_track;
        uint8_t tp = lp->target_param;
        if (tt == LFO_TRK_OFF || lp->depth <= 0.001f) continue;

        if (tt == LFO_TRK_DRONE) {
            if (tp < 3u)       eng->mod_drone[tp] += amt;
            else if (tp == 3u) eng->mod_mix_vol[0] += amt;
            else               eng->mod_mix_pan[0] += amt * 2.0f;
        } else if (tt >= LFO_TRK_TR2 && tt <= LFO_TRK_TR4) {
            uint8_t r_idx = (uint8_t)(tt - LFO_TRK_TR2);
            if (tp < 4u)       eng->mod_rings[r_idx][tp] += amt;
            else if (tp == 4u) eng->mod_mix_vol[r_idx + 1u] += amt;
            else               eng->mod_mix_pan[r_idx + 1u] += amt * 2.0f;
        } else if (tt == LFO_TRK_MASTER) {
            if (tp < 6u) eng->mod_master[tp] += amt;
        }
    }
}

void aether_engine_render_core1(AetherEngine *eng, size_t dsp_frames) {
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;
    for (int t = 0; t < 3; ++t) {
        if (eng->mix[t + 1].mute) {
            aether_memset(eng->core1_rings_l[t], 0u, dsp_frames * sizeof(float));
            aether_memset(eng->core1_rings_r[t], 0u, dsp_frames * sizeof(float));
        } else {
            aether_rings_render_mod(&eng->rings[t],
                                    eng->core1_rings_l[t], eng->core1_rings_r[t], dsp_frames,
                                    eng->mod_rings[t][0], eng->mod_rings[t][1],
                                    eng->mod_rings[t][2], eng->mod_rings[t][3]);
        }
    }
}

void aether_engine_render_core0_parallel(AetherEngine *eng, size_t dsp_frames) {
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;

    /* Runs on Core 0 IN PARALLEL with Core 1 (3x 4-Voice Rings)! */
    if (eng->mix[0].mute) {
        aether_memset(eng->scratch_drone_l, 0u, dsp_frames * sizeof(float));
        aether_memset(eng->scratch_drone_r, 0u, dsp_frames * sizeof(float));
    } else {
        /* Apply non-destructive LFO offsets to Drone params cleanly */
        float b_cut = eng->drone.params.cutoff;
        float b_hrm = eng->drone.params.harmonics;
        float b_det = eng->drone.params.detune;
        eng->drone.params.cutoff    = aether_clampf(b_cut + eng->mod_drone[0], 0.02f, 1.0f);
        eng->drone.params.harmonics = aether_clampf(b_hrm + eng->mod_drone[1], 0.0f,  1.0f);
        eng->drone.params.detune    = aether_clampf(b_det + eng->mod_drone[2], 0.0f,  1.0f);
        aether_drone_render(&eng->drone, eng->scratch_drone_l, eng->scratch_drone_r, dsp_frames);
        eng->drone.params.cutoff    = b_cut;
        eng->drone.params.harmonics = b_hrm;
        eng->drone.params.detune    = b_det;
    }

    /* Render Master Clouds with non-destructive LFO offsets */
    float c_pos = eng->clouds.params.position;
    float c_siz = eng->clouds.params.size;
    float c_tex = eng->clouds.params.texture;
    eng->clouds.params.position = aether_clampf(c_pos + eng->mod_master[1], 0.0f, 1.0f);
    eng->clouds.params.size     = aether_clampf(c_siz + eng->mod_master[2], 0.0f, 1.0f);
    eng->clouds.params.texture  = aether_clampf(c_tex + eng->mod_master[3], 0.0f, 1.0f);
    aether_clouds_process(&eng->clouds, eng->scratch_cld_in_l, eng->scratch_cld_in_r,
                          eng->scratch_cld_out_l, eng->scratch_cld_out_r, dsp_frames);
    eng->clouds.params.position = c_pos;
    eng->clouds.params.size     = c_siz;
    eng->clouds.params.texture  = c_tex;
}

void aether_engine_finish_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames) {
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;

    float *drone_l    = eng->scratch_drone_l;
    float *drone_r    = eng->scratch_drone_r;
    float *dry_l      = eng->scratch_dry_l;
    float *dry_r      = eng->scratch_dry_r;
    float *del_send_l = eng->scratch_del_l;
    float *del_send_r = eng->scratch_del_r;
    float *cld_send_l = eng->scratch_cld_in_l;
    float *cld_send_r = eng->scratch_cld_in_r;
    aether_memset(dry_l, 0u, dsp_frames * sizeof(float));
    aether_memset(dry_r, 0u, dsp_frames * sizeof(float));
    aether_memset(del_send_l, 0u, dsp_frames * sizeof(float));
    aether_memset(del_send_r, 0u, dsp_frames * sizeof(float));
    aether_memset(cld_send_l, 0u, dsp_frames * sizeof(float));
    aether_memset(cld_send_r, 0u, dsp_frames * sizeof(float));

    for (uint32_t t = 0; t < AETHER_NUM_TRACKS; ++t) {
        const float *src_l = (t == 0u) ? drone_l : eng->core1_rings_l[t - 1u];
        const float *src_r = (t == 0u) ? drone_r : eng->core1_rings_r[t - 1u];
        float vol = eng->mix[t].mute ? 0.0f : aether_clampf(eng->mix[t].volume + eng->mod_mix_vol[t], 0.0f, 1.0f);
        float pan = aether_clampf(eng->mix[t].pan + eng->mod_mix_pan[t], -1.0f, 1.0f);
        float gl = vol * (pan > 0.0f ? (1.0f - 0.5f * pan) : 1.0f);
        float gr = vol * (pan < 0.0f ? (1.0f + 0.5f * pan) : 1.0f);
        float d_s = eng->mix[t].delay_send;
        float c_s = eng->mix[t].clouds_send;

        float pk = 0.0f;
        for (size_t i = 0; i < dsp_frames; ++i) {
            float l = src_l[i] * gl;
            float r = src_r[i] * gr;
            float m = aether_fabsf(l) > aether_fabsf(r) ? aether_fabsf(l) : aether_fabsf(r);
            if (m > pk) pk = m;

            dry_l[i] += l;
            dry_r[i] += r;
            del_send_l[i] += l * d_s;
            del_send_r[i] += r * d_s;
            cld_send_l[i] += l * c_s;
            cld_send_r[i] += r * c_s;
        }
        eng->track_peak[t] = aether_one_pole(eng->track_peak[t], pk, pk > eng->track_peak[t] ? 0.4f : 0.08f);
    }

    /* 1) Global Master Morphing SVF Filter */
    float eff_cut = aether_clampf(eng->master.filter_cutoff + eng->mod_master[0], 0.02f, 1.0f);
    float mf_hz = 60.0f * aether_exp2f(eff_cut * 7.4f);
    float mf_norm = aether_clampf(mf_hz / AETHER_DSP_RATE, 0.003f, 0.45f);
    float mf_q = 0.6f + 6.5f * eng->master.filter_reso * eng->master.filter_reso;
    aether_svf_set_fq(&eng->master_svf_l, mf_norm, mf_q);
    aether_svf_set_fq(&eng->master_svf_r, mf_norm, mf_q);

    /* 2) Master Stereo Ping-Pong Delay */
    uint32_t d_len_l = (uint32_t)(900.0f + aether_clampf(eng->master.delay_time, 0.0f, 1.0f) * 14800.0f);
    uint32_t d_len_r = (uint32_t)((float)d_len_l * 0.75f);
    const uint32_t d_mask = AETHER_DELAY_LEN - 1u;
    float d_fb = aether_clampf(eng->master.delay_feedback + eng->mod_master[5], 0.0f, 0.90f);
    float d_lp = 0.14f + 0.72f * aether_clampf(eng->master.delay_tone, 0.0f, 1.0f);
    float d_mix = aether_clampf(eng->master.delay_mix, 0.0f, 1.0f);

    float *cld_out_l = eng->scratch_cld_out_l;
    float *cld_out_r = eng->scratch_cld_out_r;
    float dw = aether_clampf(eng->clouds.params.dry_wet + eng->mod_master[4], 0.0f, 1.0f);
    float dry_blend = 1.0f - dw * 0.55f;
    float wet_blend = 0.35f + dw * 0.65f;
    float mg = aether_clampf(eng->master.master_gain, 0.0f, 1.0f);
    float pk_l = 0.0f, pk_r = 0.0f;

    for (size_t i = 0; i < dsp_frames; ++i) {
        float fl = aether_svf_morph(&eng->master_svf_l, dry_l[i], eng->master.filter_morph);
        float fr = aether_svf_morph(&eng->master_svf_r, dry_r[i], eng->master.filter_morph);

        uint32_t rl = (eng->delay_ptr - d_len_l) & d_mask;
        uint32_t rr = (eng->delay_ptr - d_len_r) & d_mask;
        float tap_l = aether_s16_to_float(eng->delay_buf[0][rl]);
        float tap_r = aether_s16_to_float(eng->delay_buf[1][rr]);

        eng->delay_lp_l += d_lp * (tap_l - eng->delay_lp_l);
        eng->delay_lp_r += d_lp * (tap_r - eng->delay_lp_r);

        float wl = aether_soft_clip(del_send_l[i] + eng->delay_lp_r * d_fb);
        float wr = aether_soft_clip(del_send_r[i] + eng->delay_lp_l * d_fb);
        eng->delay_buf[0][eng->delay_ptr] = aether_float_to_s16(wl);
        eng->delay_buf[1][eng->delay_ptr] = aether_float_to_s16(wr);
        eng->delay_ptr = (eng->delay_ptr + 1u) & d_mask;

        float bl = fl + eng->delay_lp_l * d_mix;
        float br = fr + eng->delay_lp_r * d_mix;

        /* Stage next block's Clouds input buffer */
        cld_send_l[i] = aether_soft_clip(cld_send_l[i] + eng->delay_lp_l * d_mix * 0.65f);
        cld_send_r[i] = aether_soft_clip(cld_send_r[i] + eng->delay_lp_r * d_mix * 0.65f);

        float l = aether_soft_clip((bl * dry_blend + cld_out_l[i] * wet_blend) * mg);
        float r = aether_soft_clip((br * dry_blend + cld_out_r[i] * wet_blend) * mg);
        out_l[i] = l;
        out_r[i] = r;
        if (aether_fabsf(l) > pk_l) pk_l = aether_fabsf(l);
        if (aether_fabsf(r) > pk_r) pk_r = aether_fabsf(r);
    }
    eng->master_peak_l = aether_one_pole(eng->master_peak_l, pk_l, 0.25f);
    eng->master_peak_r = aether_one_pole(eng->master_peak_r, pk_r, 0.25f);
}

void aether_engine_render_core0_mix_fx(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames) {
    aether_engine_render_core0_parallel(eng, dsp_frames);
    aether_engine_finish_mix_fx(eng, out_l, out_r, dsp_frames);
}

void aether_engine_render_dsp_32k(AetherEngine *eng, float *out_l, float *out_r, size_t dsp_frames) {
    aether_engine_tick_lfos(eng, dsp_frames);
    aether_engine_render_core1(eng, dsp_frames);
    aether_engine_render_core0_parallel(eng, dsp_frames);
    aether_engine_finish_mix_fx(eng, out_l, out_r, dsp_frames);
}

void aether_engine_render_44k_s24(AetherEngine *eng, int32_t *out_lr, size_t out_frames, uint32_t master_q12) {
    const float master_scale = (float)master_q12 * (1.0f / 4096.0f) * 8388607.0f;
    size_t pos = 0u;
    while (pos < out_frames) {
        size_t chunk_out = out_frames - pos;
        if (chunk_out > AETHER_MAX_BLOCK * 2u) chunk_out = AETHER_MAX_BLOCK * 2u;
        size_t chunk_dsp = (chunk_out + 1u) >> 1;
        aether_engine_render_dsp_32k(eng, eng->dsp_out_l, eng->dsp_out_r, chunk_dsp);

        for (size_t k = 0u; k < chunk_dsp; ++k) {
            float cl = eng->dsp_out_l[k];
            float cr = eng->dsp_out_r[k];
            float ml = (eng->prev_l + cl) * 0.5f;
            float mr = (eng->prev_r + cr) * 0.5f;
            eng->prev_l = cl;
            eng->prev_r = cr;

            if (pos < out_frames) {
                out_lr[pos * 2u]      = (int32_t)aether_clampf(ml * master_scale, -8388608.0f, 8388607.0f);
                out_lr[pos * 2u + 1u] = (int32_t)aether_clampf(mr * master_scale, -8388608.0f, 8388607.0f);
                pos++;
            }
            if (pos < out_frames) {
                out_lr[pos * 2u]      = (int32_t)aether_clampf(cl * master_scale, -8388608.0f, 8388607.0f);
                out_lr[pos * 2u + 1u] = (int32_t)aether_clampf(cr * master_scale, -8388608.0f, 8388607.0f);
                pos++;
            }
        }
    }
}
