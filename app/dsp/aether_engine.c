/* SPDX-License-Identifier: MIT
 * AETHER-1 — Top-level 4-Track + Master Filter/Delay/Clouds Engine */
#include "aether_engine.h"

void aether_engine_init(AetherEngine *eng) {
    aether_memset(eng, 0u, sizeof(*eng));

    aether_drone_init(&eng->drone);
    aether_elements_init(&eng->elem[0], 0x1101A37Eu);
    aether_elements_init(&eng->elem[1], 0x2202B48Fu);
    aether_elements_init(&eng->elem[2], 0x3303C590u);
    aether_clouds_init(&eng->clouds,   0x4404D6A1u);

    aether_svf_init(&eng->master_svf_l);
    aether_svf_init(&eng->master_svf_r);

    aether_engine_load_preset(eng, 0u);
}

void aether_engine_load_preset(AetherEngine *eng, uint8_t preset_id) {
    /* Default mix & master setup */
    eng->mix[0] = (AetherTrackMix){ 0.50f,  0.00f, 0.22f, 0.62f, 0u };
    eng->mix[1] = (AetherTrackMix){ 0.88f, -0.38f, 0.55f, 0.90f, 0u };
    eng->mix[2] = (AetherTrackMix){ 0.68f,  0.38f, 0.45f, 0.82f, 0u };
    eng->mix[3] = (AetherTrackMix){ 0.84f,  0.00f, 0.62f, 0.92f, 0u };

    eng->master.filter_cutoff  = 0.72f; /* Warm velvet top-end (~4.5 kHz) */
    eng->master.filter_reso    = 0.10f;
    eng->master.filter_morph   = 0.00f; /* Smooth LP */
    eng->master.delay_time     = 0.72f; /* ~370 ms */
    eng->master.delay_feedback = 0.44f;
    eng->master.delay_tone     = 0.38f; /* Warm dark tape echoes */
    eng->master.delay_mix      = 0.30f;
    eng->master.master_gain    = 0.92f;

    if (preset_id == 0u) {
        /* Preset 0: "MIST & BOWLS" — Warm A2 Drone + Felt Modal Bowls + Silky Bowed Cello + Warm Harp + Velvet Clouds */
        eng->drone.params.algo = DRONE_ALGO_HARMONIC_PAD;
        eng->drone.params.midi_note = 45.0f; /* A2 */
        eng->drone.params.detune = 0.30f;
        eng->drone.params.harmonics = 0.32f;
        eng->drone.params.cutoff = 0.38f;
        eng->drone.params.drift = 0.55f;
        eng->drone.params.hold = 1u;

        /* Track 2 (elem[0]): Warm Felt Singing Bowl / Ceramic Bell */
        eng->elem[0].params.model = ELEM_RES_MODAL;
        eng->elem[0].params.bow_level = 0.0f;
        eng->elem[0].params.blow_level = 0.12f;
        eng->elem[0].params.strike_level = 0.85f;
        eng->elem[0].params.strike_timbre = 0.42f; /* Warm felt mallet */
        eng->elem[0].params.strike_meta = 0.10f;
        eng->elem[0].params.geometry = 0.36f;      /* Gentle resonant singing bowl */
        eng->elem[0].params.brightness = 0.44f;
        eng->elem[0].params.damping = 0.78f;
        eng->elem[0].params.position = 0.35f;

        /* Track 3 (elem[1]): Silky Warm Bowed Cello / Ambient String */
        eng->elem[1].params.model = ELEM_RES_STRING;
        eng->elem[1].params.bow_level = 0.42f;
        eng->elem[1].params.bow_timbre = 0.32f;
        eng->elem[1].params.blow_level = 0.25f;
        eng->elem[1].params.blow_timbre = 0.36f;
        eng->elem[1].params.strike_level = 0.28f;
        eng->elem[1].params.strike_timbre = 0.35f;
        eng->elem[1].params.exciter_envelope_shape = 0.80f;
        eng->elem[1].params.geometry = 0.32f;
        eng->elem[1].params.brightness = 0.40f;
        eng->elem[1].params.damping = 0.84f;
        eng->elem[1].params.position = 0.28f;

        /* Track 4 (elem[2]): Warm Nylon/Harp Sympathetic Strings */
        eng->elem[2].params.model = ELEM_RES_SYMPATHETIC;
        eng->elem[2].params.bow_level = 0.0f;
        eng->elem[2].params.blow_level = 0.08f;
        eng->elem[2].params.strike_level = 0.82f;
        eng->elem[2].params.strike_timbre = 0.45f;
        eng->elem[2].params.strike_meta = 0.44f; /* Soft finger plectrum */
        eng->elem[2].params.geometry = 0.10f;    /* Open 5th + Octave */
        eng->elem[2].params.brightness = 0.46f;
        eng->elem[2].params.damping = 0.82f;
        eng->elem[2].params.position = 0.40f;

        /* Master Clouds: Silky Unison Velvet Cloud + Wide Diffuser + Lush Warm Dattorro Reverb */
        eng->clouds.params.mode = CLOUDS_MODE_GRANULAR;
        eng->clouds.params.quality = CLOUDS_QUAL_16B_STEREO;
        eng->clouds.params.position = 0.35f;
        eng->clouds.params.size = 0.72f;         /* Long ~300ms silky grains */
        eng->clouds.params.pitch = 0.0f;         /* Warm natural cloud (no harsh chipmunk) */
        eng->clouds.params.density = 0.76f;      /* Asynchronous overlapping velvet */
        eng->clouds.params.texture = 0.70f;      /* Smooth Hann + lush allpass smear */
        eng->clouds.params.dry_wet = 0.50f;
        eng->clouds.params.stereo_spread = 0.88f;
        eng->clouds.params.feedback = 0.34f;
        eng->clouds.params.reverb = 0.68f;
        eng->clouds.params.freeze = 0u;
    } else {
        /* Preset 1: "HOLLOW WIND" — Dark 5th Organ + Blown Tube Modal + Rain Particles + Tape Looping Delay */
        eng->drone.params.algo = DRONE_ALGO_FIFTH_ORGAN;
        eng->drone.params.midi_note = 40.0f; /* E2 */
        eng->drone.params.cutoff = 0.32f;
        eng->drone.params.hold = 1u;

        eng->elem[0].params.model = ELEM_RES_MODAL;
        eng->elem[0].params.blow_level = 0.78f;
        eng->elem[0].params.blow_timbre = 0.52f;
        eng->elem[0].params.strike_level = 0.20f;
        eng->elem[0].params.geometry = 0.14f; /* Hollow wooden tube */
        eng->elem[0].params.damping = 0.72f;

        eng->elem[1].params.model = ELEM_RES_MODAL;
        eng->elem[1].params.strike_level = 0.75f;
        eng->elem[1].params.strike_meta = 0.82f; /* Granular particles */
        eng->elem[1].params.geometry = 0.64f;    /* Metallic chimes */
        eng->elem[1].params.damping = 0.80f;

        eng->elem[2].params.model = ELEM_RES_SYMPATHETIC;
        eng->elem[2].params.geometry = 0.88f; /* 5th + 9th Lydian */
        eng->elem[2].params.damping = 0.85f;

        eng->clouds.params.mode = CLOUDS_MODE_LOOPING_DELAY;
        eng->clouds.params.quality = CLOUDS_QUAL_8B_STEREO; /* Warm 2s mu-law */
        eng->clouds.params.pitch = 0.0f;
        eng->clouds.params.dry_wet = 0.55f;
        eng->clouds.params.reverb = 0.70f;
    }
}

void aether_engine_set_single_core_fallback(AetherEngine *eng, uint8_t fallback) {
    uint8_t res = fallback ? 10u : 16u;
    for (int i = 0; i < 3; ++i) {
        aether_elements_set_resolution(&eng->elem[i], res);
    }
}

void aether_engine_note_on(AetherEngine *eng, uint8_t track, float midi_note, float velocity) {
    if (track == 0u) {
        aether_drone_note_on(&eng->drone, midi_note, velocity);
    } else if (track <= 3u) {
        aether_elements_note_on(&eng->elem[track - 1u], midi_note, velocity);
    }
}

void aether_engine_note_off(AetherEngine *eng, uint8_t track) {
    if (track == 0u) {
        aether_drone_note_off(&eng->drone);
    } else if (track <= 3u) {
        aether_elements_note_off(&eng->elem[track - 1u]);
    }
}

void aether_engine_set_pressure(AetherEngine *eng, uint8_t track, float pressure) {
    if (track >= 1u && track <= 3u) {
        aether_elements_set_pressure(&eng->elem[track - 1u], pressure);
    }
}

void aether_engine_render_core1(AetherEngine *eng, size_t dsp_frames) {
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;
    for (int t = 0; t < 3; ++t) {
        if (eng->mix[t + 1].mute) {
            aether_memset(eng->core1_elem_l[t], 0u, dsp_frames * sizeof(float));
            aether_memset(eng->core1_elem_r[t], 0u, dsp_frames * sizeof(float));
        } else {
            aether_elements_render(&eng->elem[t], eng->core1_elem_l[t], eng->core1_elem_r[t], dsp_frames);
        }
    }
}

void aether_engine_render_core0_parallel(AetherEngine *eng, size_t dsp_frames) {
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;

    /* Runs on Core 0 IN PARALLEL with Core 1 (Elements Tracks 2..4)! */
    if (eng->mix[0].mute) {
        aether_memset(eng->scratch_drone_l, 0u, dsp_frames * sizeof(float));
        aether_memset(eng->scratch_drone_r, 0u, dsp_frames * sizeof(float));
    } else {
        aether_drone_render(&eng->drone, eng->scratch_drone_l, eng->scratch_drone_r, dsp_frames);
    }

    /* Render Master Clouds (Granular + Diffuser + Dattorro Reverb) from previous block's send buffer */
    aether_clouds_process(&eng->clouds, eng->scratch_cld_in_l, eng->scratch_cld_in_r,
                          eng->scratch_cld_out_l, eng->scratch_cld_out_r, dsp_frames);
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
        const float *src_l = (t == 0u) ? drone_l : eng->core1_elem_l[t - 1u];
        const float *src_r = (t == 0u) ? drone_r : eng->core1_elem_r[t - 1u];
        float vol = eng->mix[t].mute ? 0.0f : eng->mix[t].volume;
        float pan = aether_clampf(eng->mix[t].pan, -1.0f, 1.0f);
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
    float mf_hz = 60.0f * aether_exp2f(aether_clampf(eng->master.filter_cutoff, 0.0f, 1.0f) * 7.4f);
    float mf_norm = aether_clampf(mf_hz / AETHER_DSP_RATE, 0.003f, 0.45f);
    float mf_q = 0.6f + 6.5f * eng->master.filter_reso * eng->master.filter_reso;
    aether_svf_set_fq(&eng->master_svf_l, mf_norm, mf_q);
    aether_svf_set_fq(&eng->master_svf_r, mf_norm, mf_q);

    /* 2) Master Stereo Ping-Pong Delay (64 KB buffer -> ~0.74s @ 22.05kHz!) */
    uint32_t d_len_l = (uint32_t)(900.0f + aether_clampf(eng->master.delay_time, 0.0f, 1.0f) * 14800.0f);
    uint32_t d_len_r = (uint32_t)((float)d_len_l * 0.75f);
    const uint32_t d_mask = AETHER_DELAY_LEN - 1u;
    float d_fb = aether_clampf(eng->master.delay_feedback, 0.0f, 0.90f);
    float d_lp = 0.14f + 0.72f * aether_clampf(eng->master.delay_tone, 0.0f, 1.0f);
    float d_mix = aether_clampf(eng->master.delay_mix, 0.0f, 1.0f);

    float *cld_out_l = eng->scratch_cld_out_l;
    float *cld_out_r = eng->scratch_cld_out_r;
    float dw = aether_clampf(eng->clouds.params.dry_wet, 0.0f, 1.0f);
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

        /* Stage next block's Clouds input buffer (cleanly read in parallel next block!) */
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
    aether_engine_render_core1(eng, dsp_frames);
    aether_engine_render_core0_parallel(eng, dsp_frames);
    aether_engine_finish_mix_fx(eng, out_l, out_r, dsp_frames);
}

void aether_engine_render_44k_s24(AetherEngine *eng, int32_t *out_lr, size_t out_frames, uint32_t master_q12) {
    /* Exact 2:1 integer upsampling (22,050 Hz -> 44,100 Hz) */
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
