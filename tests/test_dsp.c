/* SPDX-License-Identifier: MIT
 * AETHER-1 Phase 1 Verification Harness:
 *   1. Exact FM-1 SRAM memory budget verification
 *   2. Unit tests for Drone, Elements (Modal/String/Sympathetic + Bow/Blow/Strike), Clouds (all modes + Freeze + mu-law)
 *   3. Full 4-track + Master Clouds 24s ambient musical demo rendered via FM-1 44.1kHz Q23 path */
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
    size_t sz_elem   = sizeof(AetherElements);
    size_t sz_clouds = sizeof(AetherClouds);
    size_t sz_engine = sizeof(AetherEngine);
    size_t sram_limit = 358u * 1024u; /* fm1-base + own BLE leaves ~358 KB of 464 KB packed SRAM */

    printf("  sizeof(AetherDrone)    = %7zu B (%.2f KB)\n", sz_drone,  (double)sz_drone / 1024.0);
    printf("  sizeof(AetherElements) = %7zu B (%.2f KB) x 3 = %.2f KB\n",
           sz_elem, (double)sz_elem / 1024.0, (double)(sz_elem * 3u) / 1024.0);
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
        /* Warm up slow ambient swell */
        for (int b = 0; b < 300; ++b) {
            aether_drone_render(&drone, l, r, 32u);
        }
        for (int b = 0; b < 100; ++b) {
            aether_drone_render(&drone, &l[b * 32], &r[b * 32], 32u);
        }
        float rms = 0.0f, pk = 0.0f;
        int ok = check_finite_and_rms(l, r, 3200u, &rms, &pk);
        char label[128];
        snprintf(label, sizeof(label), "Drone algo %d finite & audible (rms=%.4f, peak=%.4f)", a, rms, pk);
        CHECK(ok && rms > 0.02f && pk <= 1.0f, label);
    }
}

static void test_elements_unit(void) {
    printf("\n=== 3. Tracks 2..4 Elements Physical Modeling Unit Tests ===\n");
    static AetherElements elem;
    float l[3200], r[3200];

    const char *names[3] = { "MODAL (Mallet+Bow)", "STRING (Waveguide)", "SYMPATHETIC (3-String)" };
    for (int m = 0; m < ELEM_RES_COUNT; ++m) {
        aether_elements_init(&elem, 0x1234u + (uint32_t)m);
        elem.params.model = (AetherElemModel)m;
        elem.params.strike_level = 0.85f;
        elem.params.bow_level = (m == 0) ? 0.35f : 0.25f;
        elem.params.blow_level = 0.20f;
        elem.params.damping = 0.78f;
        aether_elements_note_on(&elem, 60.0f + (float)(m * 4), 0.85f);

        for (int b = 0; b < 100; ++b) {
            aether_elements_render(&elem, &l[b * 32], &r[b * 32], 32u);
        }
        float rms = 0.0f, pk = 0.0f;
        int ok = check_finite_and_rms(l, r, 3200u, &rms, &pk);
        char label[128];
        snprintf(label, sizeof(label), "Elements %s finite & audible (rms=%.4f, peak=%.4f)", names[m], rms, pk);
        CHECK(ok && rms > 0.01f && pk <= 1.0f, label);
    }

    /* Single-core fallback resolution test (16 modes) */
    aether_elements_init(&elem, 0x9999u);
    aether_elements_set_resolution(&elem, 16u);
    aether_elements_note_on(&elem, 64.0f, 0.9f);
    for (int b = 0; b < 100; ++b) {
        aether_elements_render(&elem, &l[b * 32], &r[b * 32], 32u);
    }
    float rms = 0.0f, pk = 0.0f;
    int ok = check_finite_and_rms(l, r, 3200u, &rms, &pk);
    CHECK(ok && rms > 0.01f && pk <= 1.0f, "Elements 16-mode single-core fallback finite & audible");
}

static void test_clouds_unit(void) {
    printf("\n=== 4. Master Clouds Granular / Reverb / Freeze / mu-law Unit Tests ===\n");
    static AetherClouds clouds;
    float in_l[32], in_r[32], out_l[3200], out_r[3200];

    /* Verify G.711 mu-law zero roundtrip & clean silent buffer */
    CHECK(aether_mulaw_to_s16(aether_s16_to_mulaw(0)) == 0,
          "mu-law zero encodes/decodes to exact silence (0)");

    /* Test all 3 modes + all 4 qualities */
    for (int mode = 0; mode < CLOUDS_MODE_COUNT; ++mode) {
        for (int qual = 0; qual < CLOUDS_QUAL_COUNT; ++qual) {
            aether_clouds_init(&clouds, 0xCAFEu + (uint32_t)(mode * 16 + qual));
            clouds.params.mode = (AetherCloudsMode)mode;
            clouds.params.quality = (AetherCloudsQuality)qual;
            clouds.params.position = 0.08f; /* within recorded region across 1s..4s buffers */
            clouds.params.size = 0.45f;
            clouds.params.dry_wet = 1.0f;
            clouds.params.density = 0.78f;
            clouds.params.texture = 0.82f; /* tests diffuser too */
            clouds.params.reverb = 0.65f;
            clouds.params.pitch = 7.0f;

            /* First verify silent input on fresh buffer produces near-zero output (catches mu-law DC bugs!) */
            memset(in_l, 0, sizeof(in_l));
            memset(in_r, 0, sizeof(in_r));
            for (int b = 0; b < 32; ++b) {
                aether_clouds_process(&clouds, in_l, in_r, &out_l[b * 32], &out_r[b * 32], 32u);
            }
            float sil_rms = 0.0f, sil_pk = 0.0f;
            check_finite_and_rms(out_l, out_r, 1024u, &sil_rms, &sil_pk);
            if (sil_pk > 0.001f) {
                fprintf(stderr, "  [FAIL] Clouds mode=%d qual=%d silent buffer DC leak (peak=%.4f)\n",
                        mode, qual, sil_pk);
                g_failures++;
            }

            /* Feed 0.6s sine burst, then verify wet tail output */
            float phase = 0.0f;
            for (int b = 0; b < 700; ++b) {
                for (int i = 0; i < 32; ++i) {
                    float s = (b < 550) ? 0.45f * sinf(phase) : 0.0f;
                    phase += 2.0f * 3.14159265f * 330.0f / 32000.0f;
                    in_l[i] = s;
                    in_r[i] = s * 0.8f;
                }
                float *ol = (b >= 600) ? &out_l[(b - 600) * 32] : out_l;
                float *or_ = (b >= 600) ? &out_r[(b - 600) * 32] : out_r;
                aether_clouds_process(&clouds, in_l, in_r, ol, or_, 32u);
            }
            float rms = 0.0f, pk = 0.0f;
            int ok = check_finite_and_rms(out_l, out_r, 3200u, &rms, &pk);
            char label[128];
            snprintf(label, sizeof(label), "Clouds mode=%d qual=%d tail finite & audible (rms=%.4f, peak=%.4f)",
                     mode, qual, rms, pk);
            CHECK(ok && rms > 0.005f && pk <= 1.0f, label);
        }
    }

    /* Long FREEZE stability test (10 seconds frozen with silence input) */
    aether_clouds_init(&clouds, 0xF4EE2Eu);
    clouds.params.dry_wet = 1.0f;
    clouds.params.density = 0.80f;
    clouds.params.reverb = 0.70f;
    float phase = 0.0f;
    for (int b = 0; b < 1000; ++b) { /* 1.0s fill */
        for (int i = 0; i < 32; ++i) {
            in_l[i] = 0.4f * sinf(phase);
            in_r[i] = 0.4f * cosf(phase * 1.5f);
            phase += 2.0f * 3.14159265f * 261.63f / 32000.0f;
        }
        aether_clouds_process(&clouds, in_l, in_r, out_l, out_r, 32u);
    }
    clouds.params.freeze = 1u;
    memset(in_l, 0, sizeof(in_l));
    memset(in_r, 0, sizeof(in_r));
    int freeze_ok = 1;
    float last_rms = 0.0f, last_pk = 0.0f;
    for (int b = 0; b < 10000; ++b) { /* 10 seconds frozen */
        float *ol = (b >= 9900) ? &out_l[(b - 9900) * 32] : out_l;
        float *or_ = (b >= 9900) ? &out_r[(b - 9900) * 32] : out_r;
        aether_clouds_process(&clouds, in_l, in_r, ol, or_, 32u);
    }
    freeze_ok = check_finite_and_rms(out_l, out_r, 3200u, &last_rms, &last_pk);
    CHECK(freeze_ok && last_rms > 0.01f && last_pk <= 1.0f,
          "Clouds 10-second FREEZE holds steady finite cloud with zero blowup");
}

static void render_4track_ambient_demo(void) {
    printf("\n=== 5. Full 4-Track + Master Clouds 24s Ambient Demo & CPU Benchmark ===\n");
    static AetherEngine eng;
    aether_engine_init(&eng);
    aether_engine_load_preset(&eng, 0u);

    const uint32_t sr = 44100u;
    const uint32_t duration_sec = 24u;
    const size_t total_frames = (size_t)sr * duration_sec;
    int16_t *wav_pcm = (int16_t *)calloc(total_frames * 2u, sizeof(int16_t));
    if (!wav_pcm) {
        fprintf(stderr, "OOM allocating demo WAV buffer\n");
        g_failures++;
        return;
    }

    /* Musical ambient script in A Dorian / Lydian (A2, E3, B3, C#4/C4, E4, G4, A4, B4) */
    typedef struct { float time_s; uint8_t track; float note; float vel; uint8_t on; } Ev;
    static const Ev events[] = {
        /* 0.0s: Track 1 Drone swells in on A2 */
        {  0.0f, 0, 45.0f, 0.80f, 1 },
        /* 1.5s: Track 2 Modal singing bowl strikes */
        {  1.5f, 1, 69.0f, 0.85f, 1 }, /* A4 */
        {  2.8f, 1, 69.0f, 0.00f, 0 },
        {  3.5f, 3, 64.0f, 0.78f, 1 }, /* Track 4 Sympathetic E4 */
        {  4.5f, 2, 57.0f, 0.72f, 1 }, /* Track 3 Bowed String A3 swell */
        {  5.5f, 1, 76.0f, 0.82f, 1 }, /* Track 2 Modal E5 */
        {  7.2f, 3, 71.0f, 0.75f, 1 }, /* Track 4 Sympathetic B4 */
        {  8.0f, 2, 60.0f, 0.78f, 1 }, /* Track 3 Bowed String C4 */
        /* 9.0s: Drone shifts subtly down to F2 (ambient emotional lift) */
        {  9.0f, 0, 41.0f, 0.80f, 1 },
        {  9.6f, 1, 72.0f, 0.85f, 1 }, /* C5 */
        { 11.2f, 3, 67.0f, 0.80f, 1 }, /* G4 */
        { 12.4f, 2, 64.0f, 0.82f, 1 }, /* E4 bowed */
        { 13.8f, 1, 74.0f, 0.88f, 1 }, /* D5 */
        /* 15.0s: Drone returns to A2, Clouds swells + Freeze at 17.5s */
        { 15.0f, 0, 45.0f, 0.80f, 1 },
        { 15.4f, 3, 69.0f, 0.84f, 1 }, /* A4 */
        { 16.5f, 1, 76.0f, 0.90f, 1 }, /* E5 */
        { 17.2f, 2, 64.0f, 0.00f, 0 },
        { 17.6f, 1, 76.0f, 0.00f, 0 },
        { 17.8f, 3, 69.0f, 0.00f, 0 },
    };
    const size_t n_events = sizeof(events) / sizeof(events[0]);
    size_t next_ev = 0u;

    int32_t block_s24[256 * 2];
    clock_t t0 = clock();

    double sum_sq = 0.0;
    int32_t max_abs_s24 = 0;
    int clip_count = 0;

    for (size_t pos = 0; pos < total_frames; pos += 128u) {
        size_t chunk = (total_frames - pos) < 128u ? (total_frames - pos) : 128u;
        float t_sec = (float)pos / (float)sr;

        while (next_ev < n_events && t_sec >= events[next_ev].time_s) {
            if (events[next_ev].on) {
                aether_engine_note_on(&eng, events[next_ev].track, events[next_ev].note, events[next_ev].vel);
            } else {
                aether_engine_note_off(&eng, events[next_ev].track);
            }
            next_ev++;
        }

        /* Automate Clouds Freeze climax (17.5s..21.5s) and gentle fade out */
        if (t_sec >= 17.5f && t_sec < 21.5f) {
            eng.clouds.params.freeze = 1u;
            eng.clouds.params.position = 0.25f + 0.35f * ((t_sec - 17.5f) / 4.0f);
            eng.clouds.params.dry_wet = 0.72f;
        } else if (t_sec >= 21.5f) {
            eng.clouds.params.freeze = 0u;
            eng.drone.params.hold = 0u;
            aether_engine_note_off(&eng, 0u);
        }

        /* Gentle Master Filter sweep in the middle */
        eng.master.filter_cutoff = 0.68f + 0.12f * sinf(t_sec * 0.35f);

        aether_engine_render_44k_s24(&eng, block_s24, chunk, 3800u); /* ~93% MASTER pot */

        for (size_t i = 0; i < chunk * 2u; ++i) {
            int32_t s24 = block_s24[i];
            int32_t a = s24 < 0 ? -s24 : s24;
            if (a > max_abs_s24) max_abs_s24 = a;
            if (a >= 8388606) clip_count++;
            double sf = (double)s24 / 8388608.0;
            sum_sq += sf * sf;
            wav_pcm[pos * 2u + i] = (int16_t)(s24 >> 8);
        }
    }

    clock_t t1 = clock();
    double elapsed_s = (double)(t1 - t0) / (double)CLOCKS_PER_SEC;
    double rt_factor = (double)duration_sec / (elapsed_s > 1e-6 ? elapsed_s : 1e-6);
    double rms_db = 20.0 * log10(sqrt(sum_sq / (double)(total_frames * 2u)) + 1e-12);
    double peak_db = 20.0 * log10((double)max_abs_s24 / 8388608.0 + 1e-12);

    printf("  Rendered 24.0s @ 44.1kHz stereo in %.3f s (%.1fx real-time on Mac)\n", elapsed_s, rt_factor);
    printf("  Audio stats: RMS = %.2f dBFS | Peak = %.2f dBFS | Hard clips = %d\n", rms_db, peak_db, clip_count);

    write_wav_s16_stereo("build/aether1_demo.wav", wav_pcm, total_frames, sr);
    free(wav_pcm);

    CHECK(rms_db > -30.0 && rms_db < -6.0, "Demo RMS level is healthy (-30 .. -6 dBFS)");
    CHECK(peak_db < -0.1 && clip_count == 0, "Zero hard digital clipping on 24-bit master bus");
    CHECK(rt_factor > 15.0, "Mac CPU throughput >> 15x real-time (strong margin for 2x 360MHz FM-1)");
}

int main(void) {
    printf("=============================================================\n");
    printf(" AETHER-1 (M-VAVE FM-1) — Phase 1 DSP Verification Suite\n");
    printf("=============================================================\n");
    test_memory_budget();
    test_drone_unit();
    test_elements_unit();
    test_clouds_unit();
    render_4track_ambient_demo();

    printf("\n=============================================================\n");
    if (g_failures == 0) {
        printf(" ALL CHECKS PASSED (0 failures) -> build/aether1_demo.wav\n");
    } else {
        printf(" FAILED: %d check(s) failed\n", g_failures);
    }
    printf("=============================================================\n");
    return g_failures == 0 ? 0 : 1;
}
