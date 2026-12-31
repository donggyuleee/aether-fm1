/* SPDX-License-Identifier: MIT
 * AETHER-1 v2.0 DSP Verification Harness:
 *   1. Exact FM-1 SRAM memory budget verification (< 358 KB)
 *   2. Unit tests for Track 1 Drone (4 algos), Tracks 2..4 4-Voice Polyphonic Rings (String/Membrane/Sympathetic),
 *      2-Slot LFO Modulation Matrix, and Master Clouds (all 12 mode x quality combos + mu-law + 10s Freeze)
 *   3. Full 4-track + 12-voice Rings + LFO + Master Clouds 24s ambient musical demo @ 44.1kHz Q23 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>

#include "aether_engine.h"

static int g_failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "  [FAIL] %s (line %d)\n", (msg), __LINE__); \
        g_failures++; \
    } else { \
        printf("  [PASS] %s\n", (msg)); \
    } \
} while (0)

static int check_finite_and_rms(const float *l, const float *r, size_t n,
                                float *out_rms, float *out_peak) {
    double sum_sq = 0.0;
    float pk = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(l[i]) || !isfinite(r[i])) return 0;
        float al = fabsf(l[i]);
        float ar = fabsf(r[i]);
        if (al > pk) pk = al;
        if (ar > pk) pk = ar;
        sum_sq += (double)l[i] * (double)l[i] + (double)r[i] * (double)r[i];
    }
    *out_rms = (float)sqrt(sum_sq / (double)(n * 2u));
    *out_peak = pk;
    return 1;
}

static void write_wav_s16_stereo(const char *path, const int16_t *pcm, size_t frames, uint32_t sample_rate) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "Cannot open %s for writing\n", path);
        g_failures++;
        return;
    }
    uint32_t data_bytes = (uint32_t)(frames * 4u);
    uint32_t riff_size = 36u + data_bytes;
    uint16_t audio_fmt = 1u;
    uint16_t channels = 2u;
    uint32_t byte_rate = sample_rate * 4u;
    uint16_t block_align = 4u;
    uint16_t bits = 16u;

    fwrite("RIFF", 1, 4, f);
    fwrite(&riff_size, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    uint32_t fmt_size = 16u;
    fwrite(&fmt_size, 4, 1, f);
    fwrite(&audio_fmt, 2, 1, f);
    fwrite(&channels, 2, 1, f);
    fwrite(&sample_rate, 4, 1, f);
    fwrite(&byte_rate, 4, 1, f);
    fwrite(&block_align, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&data_bytes, 4, 1, f);
    fwrite(pcm, 4, frames, f);
    fclose(f);
}

static void test_memory_budget(void) {
    printf("\n=== 1. FM-1 SRAM Memory Budget Verification ===\n");
    size_t sz_drone  = sizeof(AetherDrone);
    size_t sz_rings  = sizeof(AetherRings);
    size_t sz_clouds = sizeof(AetherClouds);
    size_t sz_engine = sizeof(AetherEngine);
    size_t sram_limit = 358u * 1024u;

    printf("  sizeof(AetherDrone)    = %7zu B (%.2f KB)\n", sz_drone,  (double)sz_drone / 1024.0);
    printf("  sizeof(AetherRings)    = %7zu B (%.2f KB) x 3 = %.2f KB\n",
           sz_rings, (double)sz_rings / 1024.0, (double)(sz_rings * 3u) / 1024.0);
    printf("  sizeof(AetherClouds)   = %7zu B (%.2f KB)\n", sz_clouds, (double)sz_clouds / 1024.0);
    printf("  sizeof(AetherEngine)   = %7zu B (%.2f KB) / limit %.0f KB (headroom: %.2f KB)\n",
           sz_engine, (double)sz_engine / 1024.0, (double)sram_limit / 1024.0,
           (double)(sram_limit - sz_engine) / 1024.0);

    CHECK(sz_engine < sram_limit, "Total AetherEngine fits comfortably inside FM-1 358 KB free SRAM budget");
}

static void test_drone_unit(void) {
    printf("\n=== 2. Track 1 Drone Engine Unit Tests ===\n");
    static AetherDrone drone;
    float l[3200], r[3200];
    for (int a = 0; a < DRONE_ALGO_COUNT; ++a) {
        aether_drone_init(&drone);
        drone.params.algo = (AetherDroneAlgo)a;
        drone.params.hold = 1u;
        aether_drone_note_on(&drone, 45.0f, 0.8f);
        for (int b = 0; b < 300; ++b) aether_drone_render(&drone, l, r, 32u);
        for (int b = 0; b < 100; ++b) aether_drone_render(&drone, &l[b * 32], &r[b * 32], 32u);
        float rms = 0.0f, pk = 0.0f;
        int ok = check_finite_and_rms(l, r, 3200u, &rms, &pk);
        char label[128];
        snprintf(label, sizeof(label), "Drone algo %d finite & audible (rms=%.4f, peak=%.4f)", a, rms, pk);
        CHECK(ok && rms > 0.02f && pk <= 1.0f, label);
    }
}

static void test_rings_unit(void) {
    printf("\n=== 3. Tracks 2..4 4-Voice Polyphonic Rings Unit Tests ===\n");
    static AetherRings rings;
    static const char *names[RINGS_MODEL_COUNT] = { "STRING", "MEMBRANE", "SYMPATHETIC" };
    float l[8192], r[8192];

    for (int m = 0; m < RINGS_MODEL_COUNT; ++m) {
        aether_rings_init(&rings, 0x12345678u + (uint32_t)m * 77u, (AetherRingsModel)m);
        rings.params.polyphony = 4u;
        /* Trigger 4-voice ambient chord staggered across early blocks */
        static const float chord[4] = { 57.0f, 64.0f, 69.0f, 72.0f };
        for (int b = 0; b < 64; ++b) {
            if (b < 4) aether_rings_note_on(&rings, chord[b], 0.82f);
            aether_rings_render(&rings, &l[b * 128], &r[b * 128], 128u);
        }
        float rms = 0.0f, pk = 0.0f;
        int ok = check_finite_and_rms(l, r, 8192u, &rms, &pk);
        char label[128];
        snprintf(label, sizeof(label), "Rings 4-voice %s finite & audible (rms=%.4f, peak=%.4f)", names[m], rms, pk);
        CHECK(ok && rms > 0.01f && pk <= 1.0f, label);
    }

    /* Verify mono (1-voice) and single-core fallback mode cap */
    aether_rings_init(&rings, 0xCAFEBABEu, RINGS_MODEL_MEMBRANE);
    rings.params.polyphony = 1u;
    aether_rings_set_max_modes(&rings, 8u);
    aether_rings_note_on(&rings, 60.0f, 0.9f);
    for (int b = 0; b < 64; ++b) aether_rings_render(&rings, &l[b * 128], &r[b * 128], 128u);
    float rms = 0.0f, pk = 0.0f;
    CHECK(check_finite_and_rms(l, r, 8192u, &rms, &pk) && rms > 0.008f,
          "Rings 1-voice mono + fallback mode cap finite & audible");
}

static void test_lfo_matrix_unit(void) {
    printf("\n=== 4. 2-Slot LFO Modulation Matrix Unit Tests ===\n");
    static AetherEngine eng;
    aether_engine_init(&eng);
    eng.lfo[0].rate = 0.75f;
    eng.lfo[0].shape = LFO_SHAPE_SINE;
    eng.lfo[0].depth = 0.80f;
    eng.lfo[0].target_track = LFO_TRK_TR3;
    eng.lfo[0].target_param = 0u; /* TR3 MEMBRA -> STRUCT */

    eng.lfo[1].rate = 0.60f;
    eng.lfo[1].shape = LFO_SHAPE_TRI;
    eng.lfo[1].depth = 0.70f;
    eng.lfo[1].target_track = LFO_TRK_MASTER;
    eng.lfo[1].target_param = 0u; /* MASTER -> FLT CUT */

    float base_struct = eng.rings[1].params.structure;
    float base_cut = eng.master.filter_cutoff;
    float max_mod_r = 0.0f, max_mod_m = 0.0f;

    for (int b = 0; b < 40; ++b) {
        aether_engine_tick_lfos(&eng, 128u);
        if (fabsf(eng.mod_rings[1][0]) > max_mod_r) max_mod_r = fabsf(eng.mod_rings[1][0]);
        if (fabsf(eng.mod_master[0]) > max_mod_m)   max_mod_m = fabsf(eng.mod_master[0]);
    }
    CHECK(max_mod_r > 0.20f && eng.rings[1].params.structure == base_struct,
          "LFO 1 modulates TR3 Rings STRUCT non-destructively");
    CHECK(max_mod_m > 0.20f && eng.master.filter_cutoff == base_cut,
          "LFO 2 modulates MASTER Filter Cutoff non-destructively");
}

static void test_clouds_unit(void) {
    printf("\n=== 5. Master Clouds Granular / Reverb / Freeze / mu-law Unit Tests ===\n");
    static AetherClouds clouds;
    float in_l[128], in_r[128], out_l[4096], out_r[4096];

    uint8_t mu0 = aether_s16_to_mulaw(0);
    int16_t dec0 = aether_mulaw_to_s16(mu0);
    CHECK(dec0 == 0, "mu-law zero encodes/decodes to exact silence (0)");

    for (int mode = 0; mode < CLOUDS_MODE_COUNT; ++mode) {
        for (int qual = 0; qual < CLOUDS_QUAL_COUNT; ++qual) {
            aether_clouds_init(&clouds, 0x5555AA00u + (uint32_t)(mode * 16 + qual));
            clouds.params.mode = (AetherCloudsMode)mode;
            clouds.params.quality = (AetherCloudsQuality)qual;
            clouds.params.dry_wet = 0.85f;
            clouds.params.reverb = 0.65f;
            clouds.params.feedback = 0.35f;

            for (int b = 0; b < 220; ++b) {
                for (int i = 0; i < 128; ++i) {
                    float t = (float)(b * 128 + i) / AETHER_DSP_RATE;
                    float env = (b < 140) ? 0.45f : 0.0f;
                    in_l[i] = env * sinf(6.283185f * 220.0f * t);
                    in_r[i] = env * sinf(6.283185f * 330.0f * t);
                }
                aether_clouds_process(&clouds, in_l, in_r, out_l, out_r, 128u);
            }
            memset(in_l, 0, sizeof(in_l));
            memset(in_r, 0, sizeof(in_r));
            for (int b = 0; b < 32; ++b) {
                aether_clouds_process(&clouds, in_l, in_r, &out_l[b * 128], &out_r[b * 128], 128u);
            }
            float rms = 0.0f, pk = 0.0f;
            int ok = check_finite_and_rms(out_l, out_r, 4096u, &rms, &pk);
            char label[128];
            snprintf(label, sizeof(label), "Clouds mode=%d qual=%d tail finite & audible (rms=%.4f, peak=%.4f)",
                     mode, qual, rms, pk);
            CHECK(ok && rms > 0.005f && pk <= 1.0f, label);
        }
    }

    aether_clouds_init(&clouds, 0xF7EE2E01u);
    clouds.params.mode = CLOUDS_MODE_GRANULAR;
    clouds.params.dry_wet = 1.0f;
    clouds.params.reverb = 0.70f;
    for (int b = 0; b < 64; ++b) {
        for (int i = 0; i < 128; ++i) {
            float t = (float)(b * 128 + i) / AETHER_DSP_RATE;
            in_l[i] = 0.35f * sinf(6.283185f * 261.63f * t);
            in_r[i] = 0.35f * sinf(6.283185f * 392.00f * t);
        }
        aether_clouds_process(&clouds, in_l, in_r, out_l, out_r, 128u);
    }
    clouds.params.freeze = 1u;
    memset(in_l, 0, sizeof(in_l));
    memset(in_r, 0, sizeof(in_r));
    int freeze_ok = 1;
    float last_rms = 0.0f, last_pk = 0.0f;
    for (int b = 0; b < 1700; ++b) {
        aether_clouds_process(&clouds, in_l, in_r, out_l, out_r, 128u);
        if (!check_finite_and_rms(out_l, out_r, 128u, &last_rms, &last_pk) || last_pk > 1.0f) {
            freeze_ok = 0;
            break;
        }
    }
    CHECK(freeze_ok && last_rms > 0.005f, "Clouds 10-second FREEZE holds steady finite cloud with zero blowup");
}

static void test_full_demo_and_benchmark(void) {
    printf("\n=== 6. Full 4-Track (Drone + 3x 4-Voice Rings + LFO + Clouds) 24s Demo & CPU Benchmark ===\n");
    static AetherEngine eng;
    aether_engine_init(&eng);

    const uint32_t sr = 44100u;
    const uint32_t total_sec = 24u;
    const size_t total_frames = (size_t)sr * total_sec;
    const size_t block = 256u;

    int16_t *wav_pcm = (int16_t *)calloc(total_frames * 2u, sizeof(int16_t));
    int32_t blk_q23[256 * 2];

    typedef struct { float time_s; uint8_t track; float midi; float vel; } Event;
    static const Event score[] = {
        {  0.1f, 0, 45.0f, 0.80f }, /* TR1 Drone A2 */
        {  0.8f, 1, 69.0f, 0.82f }, /* TR2 Rings String A4 */
        {  1.6f, 1, 72.0f, 0.78f }, /* TR2 String C5 (4-voice poly chord!) */
        {  2.4f, 1, 76.0f, 0.76f }, /* TR2 String E5 */
        {  3.0f, 2, 57.0f, 0.80f }, /* TR3 Rings Membrane A3 */
        {  4.0f, 2, 60.0f, 0.74f }, /* TR3 Membrane C4 */
        {  4.8f, 3, 64.0f, 0.78f }, /* TR4 Rings Sympathetic E4 */
        {  6.2f, 2, 64.0f, 0.78f }, /* TR3 Membrane E4 */
        {  7.2f, 1, 74.0f, 0.80f }, /* TR2 String D5 */
        {  8.4f, 3, 69.0f, 0.82f }, /* TR4 Sympathetic A4 */
        {  9.8f, 2, 67.0f, 0.76f }, /* TR3 Membrane G4 */
        { 11.0f, 0, 41.0f, 0.80f }, /* TR1 Drone shifts to F2 */
        { 11.6f, 1, 72.0f, 0.80f }, /* TR2 String C5 */
        { 12.6f, 3, 60.0f, 0.82f }, /* TR4 Sympathetic C4 */
        { 13.8f, 2, 65.0f, 0.78f }, /* TR3 Membrane F4 */
        { 15.0f, 1, 76.0f, 0.80f }, /* TR2 String E5 */
        { 16.5f, 3, 72.0f, 0.84f }, /* TR4 Sympathetic C5 */
        { 18.0f, 0, 45.0f, 0.78f }, /* TR1 Drone back to A2 */
        { 19.0f, 2, 62.0f, 0.72f }, /* TR3 Membrane D4 */
        { 20.5f, 1, 69.0f, 0.70f }, /* TR2 String A4 */
    };
    const size_t n_events = sizeof(score) / sizeof(score[0]);
    size_t ev_idx = 0u;

    clock_t t0 = clock();
    double sum_sq = 0.0;
    double peak = 0.0;
    uint32_t hard_clips = 0u;

    for (size_t pos = 0u; pos < total_frames; pos += block) {
        size_t todo = (total_frames - pos < block) ? (total_frames - pos) : block;
        float t_sec = (float)pos / (float)sr;

        while (ev_idx < n_events && t_sec >= score[ev_idx].time_s) {
            aether_engine_note_on(&eng, score[ev_idx].track, score[ev_idx].midi, score[ev_idx].vel);
            ev_idx++;
        }

        if (t_sec >= 16.5f && t_sec < 19.5f) {
            eng.clouds.params.freeze = 1u;
        } else {
            eng.clouds.params.freeze = 0u;
        }

        aether_engine_render_44k_s24(&eng, blk_q23, todo, 3700u);

        for (size_t i = 0u; i < todo; ++i) {
            int32_t ql = blk_q23[i * 2u];
            int32_t qr = blk_q23[i * 2u + 1u];
            if (ql >= 8388600 || ql <= -8388600 || qr >= 8388600 || qr <= -8388600) hard_clips++;
            double fl = (double)ql / 8388608.0;
            double fr = (double)qr / 8388608.0;
            sum_sq += fl * fl + fr * fr;
            if (fabs(fl) > peak) peak = fabs(fl);
            if (fabs(fr) > peak) peak = fabs(fr);
            wav_pcm[(pos + i) * 2u]      = (int16_t)(ql >> 8);
            wav_pcm[(pos + i) * 2u + 1u] = (int16_t)(qr >> 8);
        }
    }

    clock_t t1 = clock();
    double elapsed_s = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double rt_factor = (double)total_sec / (elapsed_s > 1e-6 ? elapsed_s : 1e-6);
    double rms_db = 20.0 * log10(sqrt(sum_sq / (double)(total_frames * 2u)) + 1e-9);
    double pk_db = 20.0 * log10(peak + 1e-9);

    printf("  Rendered 24.0s @ 44.1kHz stereo in %.3f s (%.1fx real-time on Mac)\n", elapsed_s, rt_factor);
    printf("  Audio stats: RMS = %.2f dBFS | Peak = %.2f dBFS | Hard clips = %u\n", rms_db, pk_db, hard_clips);

    CHECK(rms_db > -30.0 && rms_db < -6.0, "Demo RMS level is healthy (-30 .. -6 dBFS)");
    CHECK(hard_clips == 0u, "Zero hard digital clipping on 24-bit master bus");
    CHECK(rt_factor > 15.0, "Mac CPU throughput >> 15x real-time (strong margin for 2x 360MHz FM-1)");

    write_wav_s16_stereo("build/aether1_demo.wav", wav_pcm, total_frames, sr);
    free(wav_pcm);
}

int main(void) {
    printf("=============================================================\n");
    printf(" AETHER-1 v2.0 (Drone + 3x 4-Voice Rings + LFO + Clouds)\n");
    printf("=============================================================\n");
    test_memory_budget();
    test_drone_unit();
    test_rings_unit();
    test_lfo_matrix_unit();
    test_clouds_unit();
    test_full_demo_and_benchmark();

    printf("\n=============================================================\n");
    if (g_failures == 0) {
        printf(" ALL CHECKS PASSED (0 failures) -> build/aether1_demo.wav\n");
    } else {
        printf(" FAILED (%d failures)\n", g_failures);
    }
    printf("=============================================================\n");
    return g_failures ? 1 : 0;
}
