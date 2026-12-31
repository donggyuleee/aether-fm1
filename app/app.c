/* SPDX-License-Identifier: MIT
 * AETHER-1 — M-VAVE FM-1 4-Track Ambient Synthesizer Firmware
 * Track 1: Harmonic/FM/Fold Drone
 * Tracks 2..4: Mutable Instruments Elements-inspired Physical Modeling (Bow/Blow/Strike + Modal/String/Sympathetic)
 * Master Bus: Global Morphing SVF + Stereo Ping-Pong Delay + Mutable Instruments Clouds (Granular/Looper/Stretch + Reverb + Freeze)
 *
 * Built on fm1-base (MPL-2.0): Dual-core 360 MHz DSP, 240x240 RGB565 TFT, 7 Encoders, 14 Buttons, 27 Keys (APP_TOUCH). */

#include "fastmath.h"
#include "dsp/aether_engine.h"

/* ---------------------------------------------------------- Engine & Pool --- */
static AetherEngine g_eng PLAT_POOL;          /* ~290 KB in .pool / packed SRAM */
static float g_dsp_l[AETHER_MAX_BLOCK];
static float g_dsp_r[AETHER_MAX_BLOCK];
static float g_prev_l, g_prev_r;
static float g_master_smooth;
static uint8_t g_two_cores;
static volatile uint8_t g_fallback_active;

/* --------------------------------------------------------- Pages & Names --- */
enum {
    PAGE_MIX = 0,       /* HOME: 4-track levels / sends */
    PAGE_EXCITER,       /* EDIT: Elements Bow/Blow/Strike/Contour (or Drone params) */
    PAGE_RESONATOR,     /* ENV:  Elements Geometry/Brightness/Damping/Position */
    PAGE_FX_CLOUDS1,    /* FX 1: Clouds Position/Size/Pitch/Density */
    PAGE_FX_CLOUDS2,    /* FX 2: Clouds Texture/Feedback/Reverb/DryWet */
    PAGE_FX_FILTER_DLY, /* FX 3: Master Cutoff/Reso/Delay Time/Delay FB */
    PAGE_DRIFT,         /* LFO:  BPM/Drone Drift/Clouds Quality/Filter Morph */
    PAGE_SEQ,           /* SEQ:  4-track polyrhythmic ambient sequencer */
    PAGE_GLOBAL,        /* GLO:  Theme/Core2/CPU/BLE/Battery diagnostics */
    PAGE_COUNT
};

#define NUM_PRESETS 6u
static const char *const PRESET_NAMES[NUM_PRESETS] = {
    "MIST BOWLS", "HOLLOW WIND", "GLASS HALL", "CELLO FOG", "TAPE LOOPS", "RAIN CHIMES"
};
#define NUM_SELECT_SLOTS 6u
static const char *const TRACK_NAMES[NUM_SELECT_SLOTS] = {
    "TR1 DRONE", "TR2 ELM-A", "TR3 ELM-B", "TR4 ELM-C", "MASTER FX", "4-TRK MIX"
};
static const char *const DRONE_ALGO_NAMES[DRONE_ALGO_COUNT] = {
    "HARM PAD", "5TH ORGAN", "SOFT FM", "WARM FOLD"
};
static const char *const ELEM_MODEL_NAMES[ELEM_RES_COUNT] = {
    "MODAL", "STRING", "SYMPATH"
};
static const char *const CLOUDS_MODE_NAMES[CLOUDS_MODE_COUNT] = {
    "GRANULAR", "LOOP DLY", "STRETCH"
};
static const char *const CLOUDS_QUAL_NAMES[CLOUDS_QUAL_COUNT] = {
    "16B ST", "16B MO", "8B ST", "8B MO"
};
#define NUM_SCALES 8u
typedef struct {
    const char *name;
    uint8_t count;
    uint8_t deg[7];
} ScaleDef;

static const ScaleDef SCALES[NUM_SCALES] = {
    { "MIN PENT", 5u, { 0, 3, 5, 7, 10, 0, 0 } },
    { "MAJ PENT", 5u, { 0, 2, 4, 7, 9,  0, 0 } },
    { "DORIAN",   7u, { 0, 2, 3, 5, 7,  9, 10 } },
    { "LYDIAN",   7u, { 0, 2, 4, 6, 7,  9, 11 } },
    { "HIRAJOSH", 5u, { 0, 2, 3, 7, 8,  0, 0 } },
    { "IN-SEN",   5u, { 0, 1, 5, 7, 10, 0, 0 } },
    { "SUS4 5TH", 4u, { 0, 5, 7, 10, 0, 0, 0 } },
    { "AEOLIAN",  7u, { 0, 2, 3, 5, 7,  8, 10 } }
};
static const char *const ROOT_NAMES[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};
static const char *const PITCH_MODE_NAMES[4] = {
    "WALK", "1 OCT", "2 OCT", "3 OCT"
};

/* ----------------------------------------------------- Persistent State --- */
#define AETHER_MAGIC 0x41455432u /* "AET2" */

typedef struct {
    uint8_t steps[16];      /* 0 = off, else MIDI note */
    uint8_t length;         /* 4..16 polyrhythmic loop length */
    uint8_t prob;           /* 0..100% trigger probability */
    uint8_t pitch_rnd;      /* 0..100% real-time scale pitch randomization */
    uint8_t pitch_mode;     /* 0 = WALK, 1 = 1 OCT, 2 = 2 OCT, 3 = 3 OCT */
} SeqTrack;

typedef struct {
    uint32_t magic;
    int8_t octave;          /* -2..+2 */
    uint8_t preset;         /* 0..NUM_PRESETS-1 */
    uint8_t theme;          /* 0..4 */
    uint8_t ble_off;        /* 0 = BLE on, 1 = off */
    uint8_t bpm;            /* 40..160 */
    uint8_t gen_auto;       /* B_ARP generative auto-trigger */
    uint8_t seq_root;       /* 0..11 (C..B) */
    uint8_t seq_scale;      /* 0..NUM_SCALES-1 */
    AetherDroneParams drone;
    AetherElemParams elem[3];
    AetherTrackMix mix[4];
    AetherMasterParams master;
    AetherCloudsParams clouds;
    SeqTrack seq[4];
} AetherSaveState;

static AetherSaveState g_save;
static uint8_t g_dirty;

/* ----------------------------------------------------- Sequencer State --- */
static volatile uint8_t g_seq_playing;
static volatile uint8_t g_seq_pos[4];
static int8_t g_seq_walk[4];
static uint32_t g_seq_sample_acc;
static AetherRng g_seq_rng;
static uint32_t g_gen_countdown;

/* -------------------------------------------------------- MIDI Monitor --- */
static volatile uint32_t g_midi_count;
static volatile uint32_t g_midi_last;
static volatile uint32_t g_midi_last_port;

/* ------------------------------------------------------------ UI State --- */
static struct {
    uint8_t track;          /* 0..3 tracks, 4 = master */
    uint8_t page;           /* PAGE_* */
    uint8_t subpage;        /* 0 or 1 for EDIT/HOME alternate params */
    uint8_t redraw;
    uint32_t keys;
    uint32_t btn;
    uint8_t vel[NKEYS];
    uint8_t prs[NKEYS];
    uint8_t note[NKEYS];
    int32_t last_key;
    uint32_t rec_down_ms;
    char msg[2][24];
    uint32_t msg_until;
} ui;

/* --------------------------------------------------------- Tiny Strings --- */
static void text_cat(char *d, const char *s) {
    while (*d) d++;
    while (*s) *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b) {
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do { t[n++] = (char)('0' + u % 10u); } while ((u /= 10u) && n < 11);
    if (v < 0) *b++ = '-';
    while (n) *b++ = t[--n];
    *b = 0;
}

static void pct_text(float v, char *b) {
    int32_t p = (int32_t)(aether_clampf(v, 0.0f, 1.0f) * 100.0f + 0.5f);
    int_text(p, b);
    text_cat(b, "%");
}

static void signed_text(int32_t v, char *b) {
    if (v > 0) {
        b[0] = '+';
        int_text(v, b + 1);
    } else {
        int_text(v, b);
    }
}

void app_say(const char *a, const char *b) {
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++) ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++) ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1200u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* ----------------------------------------------- Scale & Pitch Helpers --- */
static uint8_t scale_note_at(int32_t base_oct_c, int32_t deg_idx) {
    const ScaleDef *sc = &SCALES[g_save.seq_scale % NUM_SCALES];
    int32_t cnt = (int32_t)sc->count;
    int32_t oct = deg_idx / cnt;
    int32_t rem = deg_idx % cnt;
    if (rem < 0) { rem += cnt; oct--; }
    int32_t note = base_oct_c + (int32_t)(g_save.seq_root % 12u) + oct * 12 + (int32_t)sc->deg[rem];
    if (note < 28) note = 28;
    if (note > 96) note = 96;
    return (uint8_t)note;
}

static uint8_t quantize_to_scale(uint8_t midi) {
    const ScaleDef *sc = &SCALES[g_save.seq_scale % NUM_SCALES];
    int32_t root = (int32_t)(g_save.seq_root % 12u);
    int32_t rel = ((int32_t)midi - root) % 12;
    if (rel < 0) rel += 12;
    int32_t best_diff = 12;
    int32_t best_deg = 0;
    for (uint8_t i = 0; i < sc->count; ++i) {
        int32_t d = (int32_t)sc->deg[i] - rel;
        if (d > 6) d -= 12;
        if (d < -6) d += 12;
        int32_t ad = d < 0 ? -d : d;
        if (ad < best_diff) { best_diff = ad; best_deg = d; }
    }
    int32_t out = (int32_t)midi + best_deg;
    if (out < 28) out += 12;
    if (out > 96) out -= 12;
    return (uint8_t)out;
}

static uint8_t seq_resolve_note(uint8_t t, uint8_t stored_note) {
    const ScaleDef *sc = &SCALES[g_save.seq_scale % NUM_SCALES];
    uint8_t rnd = g_save.seq[t].pitch_rnd;
    if (rnd == 0u || (aether_rng_u32(&g_seq_rng) % 100u) >= rnd) {
        return quantize_to_scale(stored_note);
    }
    int32_t base_c = (t == 0u) ? 36 : ((t == 2u) ? 48 : 60);
    uint8_t mode = g_save.seq[t].pitch_mode & 3u;
    int32_t cnt = (int32_t)sc->count;
    if (mode == 0u) {
        /* WALK: smooth melodic step (-2, -1, +1, +2 degrees) within 2 octaves */
        static const int8_t STEPS[4] = { -2, -1, 1, 2 };
        int32_t span = cnt * 2;
        int32_t next = (int32_t)g_seq_walk[t] + (int32_t)STEPS[aether_rng_u32(&g_seq_rng) & 3u];
        if (next < 0) next = -next;
        if (next >= span) next = span * 2 - 2 - next;
        if (next < 0) next = 0;
        g_seq_walk[t] = (int8_t)next;
        return scale_note_at(base_c, next);
    }
    int32_t octs = (int32_t)mode; /* 1, 2, or 3 octaves */
    if (mode == 3u && base_c >= 60) base_c = 48;
    int32_t deg = (int32_t)(aether_rng_u32(&g_seq_rng) % (uint32_t)(cnt * octs));
    return scale_note_at(base_c, deg);
}

/* ----------------------------------------------------- Curated Presets --- */
static void seq_load_ambient_defaults(void) {
    aether_memset(g_save.seq, 0u, sizeof(g_save.seq));
    g_save.seq_root = 9u;  /* A */
    g_save.seq_scale = 2u; /* DORIAN */
    /* Track 1 Drone: slow 16-step root anchor (steady by default) */
    g_save.seq[0].length = 16u;
    g_save.seq[0].prob = 100u;
    g_save.seq[0].pitch_rnd = 0u;
    g_save.seq[0].pitch_mode = 0u;
    g_save.seq[0].steps[0] = 45u;  /* A2 */
    g_save.seq[0].steps[8] = 41u;  /* F2 */
    /* Track 2 Modal Bowls: sparse 13-step polyrhythm with gentle scale walk */
    g_save.seq[1].length = 13u;
    g_save.seq[1].prob = 75u;
    g_save.seq[1].pitch_rnd = 35u;
    g_save.seq[1].pitch_mode = 0u; /* WALK */
    g_save.seq[1].steps[0] = 69u;  /* A4 */
    g_save.seq[1].steps[5] = 76u;  /* E5 */
    g_save.seq[1].steps[9] = 72u;  /* C5 */
    /* Track 3 Bowed String: slow 15-step counter-melody */
    g_save.seq[2].length = 15u;
    g_save.seq[2].prob = 68u;
    g_save.seq[2].pitch_rnd = 25u;
    g_save.seq[2].pitch_mode = 0u; /* WALK */
    g_save.seq[2].steps[2] = 57u;  /* A3 */
    g_save.seq[2].steps[10] = 64u; /* E4 */
    /* Track 4 Sympathetic Harp: gentle 11-step chimes */
    g_save.seq[3].length = 11u;
    g_save.seq[3].prob = 72u;
    g_save.seq[3].pitch_rnd = 40u;
    g_save.seq[3].pitch_mode = 2u; /* 2 OCT */
    g_save.seq[3].steps[3] = 64u;  /* E4 */
    g_save.seq[3].steps[7] = 71u;  /* B4 */
    g_save.seq[3].steps[10] = 74u; /* D5 */
}

static void sync_engine_to_save(void) {
    g_save.drone  = g_eng.drone.params;
    g_save.elem[0] = g_eng.elem[0].params;
    g_save.elem[1] = g_eng.elem[1].params;
    g_save.elem[2] = g_eng.elem[2].params;
    for (int i = 0; i < 4; ++i) g_save.mix[i] = g_eng.mix[i];
    g_save.master = g_eng.master;
    g_save.clouds = g_eng.clouds.params;
}

static void sync_save_to_engine(void) {
    g_eng.drone.params  = g_save.drone;
    g_eng.elem[0].params = g_save.elem[0];
    g_eng.elem[1].params = g_save.elem[1];
    g_eng.elem[2].params = g_save.elem[2];
    for (int i = 0; i < 4; ++i) g_eng.mix[i] = g_save.mix[i];
    g_eng.master = g_save.master;
    g_eng.clouds.params = g_save.clouds;
}

static void apply_factory_preset(uint8_t idx) {
    idx %= NUM_PRESETS;
    aether_engine_load_preset(&g_eng, idx == 1u ? 1u : 0u);

    if (idx == 2u) {
        /* GLASS HALL: Soft FM Drone + High Glass Modal + +12st Subtle Shimmer Clouds */
        g_eng.drone.params.algo = DRONE_ALGO_SOFT_FM;
        g_eng.drone.params.midi_note = 48.0f; /* C3 */
        g_eng.elem[0].params.geometry = 0.52f;
        g_eng.elem[0].params.brightness = 0.55f;
        g_eng.elem[0].params.damping = 0.85f;
        g_eng.clouds.params.pitch = 12.0f;
        g_eng.clouds.params.dry_wet = 0.42f;
        g_eng.clouds.params.reverb = 0.78f;
        g_eng.master.filter_cutoff = 0.66f;
    } else if (idx == 3u) {
        /* CELLO FOG: Warm Fold Drone + Deep Bowed Strings + Dark Clouds */
        g_eng.drone.params.algo = DRONE_ALGO_WARM_FOLD;
        g_eng.drone.params.midi_note = 38.0f; /* D2 */
        g_eng.drone.params.cutoff = 0.30f;
        g_eng.elem[0].params.model = ELEM_RES_STRING;
        g_eng.elem[0].params.bow_level = 0.55f;
        g_eng.elem[0].params.strike_level = 0.15f;
        g_eng.elem[1].params.model = ELEM_RES_STRING;
        g_eng.elem[1].params.bow_level = 0.50f;
        g_eng.clouds.params.mode = CLOUDS_MODE_STRETCH;
        g_eng.clouds.params.reverb = 0.75f;
    } else if (idx == 4u) {
        /* TAPE LOOPS: 8-bit mu-law 2s Stereo Looping Delay + Warm Harp */
        g_eng.drone.params.algo = DRONE_ALGO_FIFTH_ORGAN;
        g_eng.clouds.params.mode = CLOUDS_MODE_LOOPING_DELAY;
        g_eng.clouds.params.quality = CLOUDS_QUAL_8B_STEREO;
        g_eng.clouds.params.feedback = 0.52f;
        g_eng.clouds.params.reverb = 0.65f;
        g_eng.clouds.params.dry_wet = 0.58f;
    } else if (idx == 5u) {
        /* RAIN CHIMES: Particles Exciter + Lydian Sympathetic + 4s Mono Clouds */
        g_eng.elem[0].params.strike_meta = 0.80f; /* Particles */
        g_eng.elem[0].params.geometry = 0.42f;
        g_eng.elem[2].params.geometry = 0.90f;    /* 5th + 9th */
        g_eng.clouds.params.quality = CLOUDS_QUAL_8B_MONO;
        g_eng.clouds.params.size = 0.80f;
        g_eng.clouds.params.reverb = 0.76f;
    }
    g_save.preset = idx;
    sync_engine_to_save();
}

static void state_defaults(void) {
    aether_memset(&g_save, 0u, sizeof(g_save));
    g_save.magic = AETHER_MAGIC;
    g_save.octave = 0;
    g_save.preset = 0u;
    g_save.theme = 2u; /* CYAN ambient theme */
    g_save.ble_off = 0u;
    g_save.bpm = 68u;
    g_save.gen_auto = 0u;
    seq_load_ambient_defaults();
    apply_factory_preset(0u);
}

static void state_load(void) {
    if (plat_store_load(OBJ_SETTINGS, &g_save, sizeof(g_save)) == (int)sizeof(g_save) &&
        g_save.magic == AETHER_MAGIC &&
        g_save.octave >= -2 && g_save.octave <= 2 &&
        g_save.bpm >= 40u && g_save.bpm <= 160u &&
        g_save.seq_root < 12u && g_save.seq_scale < NUM_SCALES &&
        g_save.preset < NUM_PRESETS) {
        sync_save_to_engine();
    } else {
        state_defaults();
    }
}

int aether_ble_off(void) { return g_save.ble_off; }

/* -------------------------------------------------- Dual-Core DSP & Audio --- */
static void aether_core1_job(uint32_t dsp_frames) {
    aether_engine_render_core1(&g_eng, (size_t)dsp_frames);
}

static void handle_midi_in(void) {
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu;
        uint32_t d1 = (pkt >> 16) & 0x7Fu;
        uint32_t d2 = (pkt >> 24) & 0x7Fu;
        if (st == 0xF8u || st == 0xFEu) continue;
        g_midi_last = pkt;
        g_midi_last_port = (uint32_t)port;
        g_midi_count++;

        uint32_t msg = st & 0xF0u;
        uint8_t ch = (uint8_t)(st & 0x0Fu);
        uint8_t trk = (ch < 4u) ? ch : (ui.track < 4u ? ui.track : 1u);

        if (msg == 0x90u && d2 > 0u) {
            aether_engine_note_on(&g_eng, trk, (float)d1, (float)d2 * (1.0f / 127.0f));
        } else if (msg == 0x80u || (msg == 0x90u && d2 == 0u)) {
            aether_engine_note_off(&g_eng, trk);
        } else if (msg == 0xA0u || msg == 0xD0u) {
            float prs = (float)(msg == 0xD0u ? d1 : d2) * (1.0f / 127.0f);
            aether_engine_set_pressure(&g_eng, trk, prs);
        } else if (msg == 0xB0u) {
            float val = (float)d2 * (1.0f / 127.0f);
            if (d1 == 74u)      g_eng.master.filter_cutoff = val;
            else if (d1 == 71u) g_eng.master.filter_reso   = val;
            else if (d1 == 91u) g_eng.clouds.params.reverb = val;
            else if (d1 == 93u) g_eng.clouds.params.dry_wet = val;
            else if (d1 == 64u) g_eng.clouds.params.freeze = (d2 >= 64u) ? 1u : 0u;
        }
    }
}

static void tick_sequencer(uint32_t out_frames) {
    /* Optional generative ambient auto-seeder (B_ARP) follows active ROOT + SCALE */
    if (g_save.gen_auto) {
        if (g_gen_countdown <= out_frames) {
            const ScaleDef *sc = &SCALES[g_save.seq_scale % NUM_SCALES];
            uint8_t trk = (uint8_t)(1u + (aether_rng_u32(&g_seq_rng) % 3u));
            int32_t deg = (int32_t)(aether_rng_u32(&g_seq_rng) % (uint32_t)(sc->count * 2u));
            uint8_t note = scale_note_at(57, deg);
            float vel = 0.55f + 0.35f * aether_rng_unit(&g_seq_rng);
            aether_engine_note_on(&g_eng, trk, (float)note, vel);
            /* Next trigger in 1.2s .. 3.4s */
            g_gen_countdown = 52000u + (aether_rng_u32(&g_seq_rng) % 98000u);
        } else {
            g_gen_countdown -= out_frames;
        }
    }

    if (!g_seq_playing) return;
    /* 16th-note step duration at 44.1 kHz */
    uint32_t bpm = g_save.bpm < 40u ? 40u : g_save.bpm;
    uint32_t step_samples = (44100u * 15u) / bpm;
    g_seq_sample_acc += out_frames;
    if (g_seq_sample_acc >= step_samples) {
        g_seq_sample_acc -= step_samples;
        for (uint8_t t = 0; t < 4u; ++t) {
            uint8_t len = g_save.seq[t].length;
            if (len < 4u || len > 16u) len = 16u;
            uint8_t step = g_seq_pos[t] % len;
            uint8_t note = g_save.seq[t].steps[step];
            if (note > 0u) {
                uint32_t roll = aether_rng_u32(&g_seq_rng) % 100u;
                if (roll < g_save.seq[t].prob) {
                    uint8_t play_note = seq_resolve_note(t, note);
                    float vel = 0.65f + 0.25f * aether_rng_unit(&g_seq_rng);
                    aether_engine_note_on(&g_eng, t, (float)play_note, vel);
                }
            } else if (t > 0u) {
                aether_engine_note_off(&g_eng, t);
            }
            g_seq_pos[t] = (uint8_t)((step + 1u) % len);
        }
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12) {
    /* 1) Process MIDI & Sequencer before spawning Core 1 */
    handle_midi_in();
    tick_sequencer(n);

    /* 2) Exact 2:1 DSP frame count (256 @ 44.1kHz -> 128 @ 22.05kHz) */
    uint32_t dsp_frames = (n + 1u) >> 1;
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;

    /* 3) TRUE 50/50 DUAL-CORE OVERLAP:
     *    - Core 1 renders Elements Tracks 2..4
     *    - Core 0 SIMULTANEOUSLY renders Drone + Master Clouds! */
    int on2 = g_two_cores && !g_fallback_active && plat_cpu2_on() && plat_cpu2_run(aether_core1_job, dsp_frames);
    aether_engine_render_core0_parallel(&g_eng, dsp_frames);
    if (!on2 || plat_cpu2_wait() != 0) {
        if (on2 && !g_fallback_active) {
            g_fallback_active = 1u;
            aether_engine_set_single_core_fallback(&g_eng, 1u);
        }
        aether_core1_job(dsp_frames);
    }
    aether_engine_finish_mix_fx(&g_eng, g_dsp_l, g_dsp_r, dsp_frames);

    /* 4) Exact 2:1 midpoint upsample (22.05 kHz -> 44.1 kHz Q23) with smooth MASTER gain */
    float target_master = (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f;
    uint32_t out_i = 0u;
    for (uint32_t k = 0u; k < dsp_frames; ++k) {
        g_master_smooth += (target_master - g_master_smooth) * 0.008f;
        float cl = g_dsp_l[k];
        float cr = g_dsp_r[k];
        float ml = (g_prev_l + cl) * 0.5f;
        float mr = (g_prev_r + cr) * 0.5f;
        g_prev_l = cl;
        g_prev_r = cr;

        if (out_i < n) {
            lr[2u * out_i]      = (int32_t)aether_clampf(ml * g_master_smooth, -8388608.0f, 8388607.0f);
            lr[2u * out_i + 1u] = (int32_t)aether_clampf(mr * g_master_smooth, -8388608.0f, 8388607.0f);
            out_i++;
        }
        if (out_i < n) {
            lr[2u * out_i]      = (int32_t)aether_clampf(cl * g_master_smooth, -8388608.0f, 8388607.0f);
            lr[2u * out_i + 1u] = (int32_t)aether_clampf(cr * g_master_smooth, -8388608.0f, 8388607.0f);
            out_i++;
        }
    }
}

void app_panic(void) {
    g_seq_playing = 0u;
    g_eng.drone.params.hold = 0u;
    for (uint8_t t = 0; t < 4u; ++t) aether_engine_note_off(&g_eng, t);
}

void app_init(void) {
    aether_engine_init(&g_eng);
    aether_rng_seed(&g_seq_rng, 0xA37E5E01u);
    state_load();
    g_gen_countdown = 44100u;

    /* Activate FM-1 Second Core (360 MHz dual-core DSP) with safe single-core fallback */
    if (plat_cpu2_set(1) == 0) {
        g_two_cores = 1u;
        g_fallback_active = 0u;
        aether_engine_set_single_core_fallback(&g_eng, 0u);
    } else {
        g_two_cores = 0u;
        g_fallback_active = 1u;
        aether_engine_set_single_core_fallback(&g_eng, 1u);
    }
}

/* ----------------------------------------------------- Parameter Editing --- */
static void step_float(float *p, int32_t d, float step, float lo, float hi) {
    *p = aether_clampf(*p + (float)d * step, lo, hi);
    g_dirty = 1u;
}

static void edit_knob(uint32_t k_idx, int32_t d) {
    /* k_idx: 0..3 for K1..K4 */
    uint8_t t = ui.track < 4u ? ui.track : 1u;
    AetherElemParams *ep = (t >= 1u && t <= 3u) ? &g_eng.elem[t - 1u].params : &g_eng.elem[0].params;

    switch (ui.page) {
    case PAGE_MIX:
        if (ui.track == 5u) {
            /* 4-TRK MIX slot: subpage 0 = ALL VOL, 1 = ALL CLD SEND, 2 = ALL MUTE */
            if (ui.subpage == 0u) {
                step_float(&g_eng.mix[k_idx].volume, d, 0.03f, 0.0f, 1.0f);
            } else if (ui.subpage == 1u) {
                step_float(&g_eng.mix[k_idx].clouds_send, d, 0.04f, 0.0f, 1.0f);
            } else {
                g_eng.mix[k_idx].mute = (uint8_t)!g_eng.mix[k_idx].mute;
                g_dirty = 1u;
            }
        } else if (ui.subpage == 0u) {
            /* Per-track channel strip: K1 VOL, K2 PAN, K3 DLY SEND, K4 CLD SEND */
            if (k_idx == 0u) step_float(&g_eng.mix[t].volume, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&g_eng.mix[t].pan, d, 0.08f, -1.0f, 1.0f);
            else if (k_idx == 2u) step_float(&g_eng.mix[t].delay_send, d, 0.04f, 0.0f, 1.0f);
            else step_float(&g_eng.mix[t].clouds_send, d, 0.04f, 0.0f, 1.0f);
        } else {
            /* Subpage 1: quick all-4-track volumes */
            step_float(&g_eng.mix[k_idx].volume, d, 0.03f, 0.0f, 1.0f);
        }
        break;
    case PAGE_EXCITER:
        if (ui.track == 0u) {
            if (k_idx == 0u) step_float(&g_eng.drone.params.detune, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&g_eng.drone.params.harmonics, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&g_eng.drone.params.cutoff, d, 0.03f, 0.04f, 0.96f);
            else step_float(&g_eng.drone.params.drift, d, 0.03f, 0.0f, 1.0f);
        } else if (ui.subpage == 0u) {
            if (k_idx == 0u) step_float(&ep->bow_level, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&ep->blow_level, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&ep->strike_level, d, 0.03f, 0.0f, 1.0f);
            else step_float(&ep->exciter_envelope_shape, d, 0.03f, 0.0f, 1.0f);
        } else {
            if (k_idx == 0u) step_float(&ep->bow_timbre, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&ep->blow_timbre, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&ep->strike_timbre, d, 0.03f, 0.0f, 1.0f);
            else step_float(&ep->strike_meta, d, 0.04f, 0.0f, 1.0f);
        }
        break;
    case PAGE_RESONATOR:
        if (ui.track == 0u) {
            if (k_idx == 0u) step_float(&g_eng.drone.params.cutoff, d, 0.03f, 0.04f, 0.96f);
            else if (k_idx == 1u) step_float(&g_eng.drone.params.drift, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&g_eng.drone.params.stereo_width, d, 0.04f, 0.0f, 1.0f);
            else { g_eng.drone.params.hold = (uint8_t)!g_eng.drone.params.hold; g_dirty = 1u; }
        } else {
            if (k_idx == 0u) step_float(&ep->geometry, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&ep->brightness, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&ep->damping, d, 0.03f, 0.05f, 0.98f);
            else step_float(&ep->position, d, 0.03f, 0.0f, 1.0f);
        }
        break;
    case PAGE_FX_CLOUDS1:
        if (k_idx == 0u) step_float(&g_eng.clouds.params.position, d, 0.03f, 0.0f, 1.0f);
        else if (k_idx == 1u) step_float(&g_eng.clouds.params.size, d, 0.03f, 0.0f, 1.0f);
        else if (k_idx == 2u) step_float(&g_eng.clouds.params.pitch, d, 1.0f, -24.0f, 24.0f);
        else step_float(&g_eng.clouds.params.density, d, 0.03f, 0.0f, 1.0f);
        break;
    case PAGE_FX_CLOUDS2:
        if (k_idx == 0u) step_float(&g_eng.clouds.params.texture, d, 0.03f, 0.0f, 1.0f);
        else if (k_idx == 1u) step_float(&g_eng.clouds.params.feedback, d, 0.03f, 0.0f, 0.90f);
        else if (k_idx == 2u) step_float(&g_eng.clouds.params.reverb, d, 0.03f, 0.0f, 1.0f);
        else step_float(&g_eng.clouds.params.dry_wet, d, 0.03f, 0.0f, 1.0f);
        break;
    case PAGE_FX_FILTER_DLY:
        if (k_idx == 0u) step_float(&g_eng.master.filter_cutoff, d, 0.03f, 0.04f, 1.0f);
        else if (k_idx == 1u) step_float(&g_eng.master.filter_reso, d, 0.03f, 0.0f, 0.90f);
        else if (k_idx == 2u) step_float(&g_eng.master.delay_time, d, 0.03f, 0.0f, 1.0f);
        else step_float(&g_eng.master.delay_feedback, d, 0.03f, 0.0f, 0.88f);
        break;
    case PAGE_DRIFT:
        if (k_idx == 0u) {
            int32_t b = clamp((int32_t)g_save.bpm + d * 2, 40, 160);
            g_save.bpm = (uint8_t)b;
            g_dirty = 1u;
        } else if (k_idx == 1u) {
            step_float(&g_eng.drone.params.drift, d, 0.04f, 0.0f, 1.0f);
        } else if (k_idx == 2u) {
            int32_t q = ((int32_t)g_eng.clouds.params.quality + d + (int32_t)CLOUDS_QUAL_COUNT) % (int32_t)CLOUDS_QUAL_COUNT;
            g_eng.clouds.params.quality = (AetherCloudsQuality)q;
            g_dirty = 1u;
        } else {
            step_float(&g_eng.master.filter_morph, d, 0.05f, 0.0f, 1.0f);
        }
        break;
    case PAGE_SEQ:
        if (ui.subpage == 0u) {
            if (k_idx == 0u) {
                g_save.bpm = (uint8_t)clamp((int32_t)g_save.bpm + d * 2, 40, 160);
                g_dirty = 1u;
            } else if (k_idx == 1u) {
                g_save.seq[t].prob = (uint8_t)clamp((int32_t)g_save.seq[t].prob + d * 5, 0, 100);
                g_dirty = 1u;
            } else if (k_idx == 2u) {
                g_save.seq[t].length = (uint8_t)clamp((int32_t)g_save.seq[t].length + d, 4, 16);
                g_dirty = 1u;
            } else {
                /* Randomize gentle ambient pattern in active ROOT + SCALE */
                const ScaleDef *sc = &SCALES[g_save.seq_scale % NUM_SCALES];
                int32_t base_c = (t == 0u) ? 36 : ((t == 2u) ? 48 : 60);
                for (int s = 0; s < 16; ++s) {
                    uint32_t r = aether_rng_u32(&g_seq_rng);
                    g_save.seq[t].steps[s] = (r % 5u == 0u)
                        ? scale_note_at(base_c, (int32_t)(r % (uint32_t)(sc->count * 2u)))
                        : 0u;
                }
                g_dirty = 1u;
                app_say("SEQ", "RANDOMIZED");
            }
        } else {
            /* SEQ 2/2: Scale & Real-Time Pitch Drift (Marbles / Turing Machine style) */
            if (k_idx == 0u) {
                g_save.seq_root = (uint8_t)(((int32_t)g_save.seq_root + d + 12) % 12);
                g_dirty = 1u;
                app_say("ROOT", ROOT_NAMES[g_save.seq_root]);
            } else if (k_idx == 1u) {
                g_save.seq_scale = (uint8_t)(((int32_t)g_save.seq_scale + d + (int32_t)NUM_SCALES) % (int32_t)NUM_SCALES);
                g_dirty = 1u;
                app_say("SCALE", SCALES[g_save.seq_scale].name);
            } else if (k_idx == 2u) {
                g_save.seq[t].pitch_rnd = (uint8_t)clamp((int32_t)g_save.seq[t].pitch_rnd + d * 5, 0, 100);
                g_dirty = 1u;
            } else {
                g_save.seq[t].pitch_mode = (uint8_t)(((int32_t)g_save.seq[t].pitch_mode + d + 4) % 4);
                g_dirty = 1u;
                app_say("PITCH", PITCH_MODE_NAMES[g_save.seq[t].pitch_mode]);
            }
        }
        break;
    case PAGE_GLOBAL:
        if (k_idx == 0u) {
            g_save.theme = (uint8_t)(((int32_t)g_save.theme + d + (int32_t)NPALETTES) % (int32_t)NPALETTES);
            palette_set(g_save.theme);
            g_dirty = 1u;
        } else if (k_idx == 1u) {
            g_eng.drone.params.hold = (uint8_t)!g_eng.drone.params.hold;
            g_dirty = 1u;
        } else if (k_idx == 2u) {
            step_float(&g_eng.master.delay_tone, d, 0.04f, 0.0f, 1.0f);
        } else {
            step_float(&g_eng.master.delay_mix, d, 0.04f, 0.0f, 1.0f);
        }
        break;
    default:
        break;
    }
    sync_engine_to_save();
}

/* ---------------------------------------------------------- Panel Input --- */
static void handle_input(void) {
    static const uint8_t WK[16] = PLAT_WHITE_KEYS;
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;

    touch_poll();
    keys = touch_keys();

    /* 27 Keys: on SEQ page, white keys toggle steps in active ROOT + SCALE; otherwise play active track */
    if (ui.page == PAGE_SEQ) {
        uint8_t t = ui.track < 4u ? ui.track : 1u;
        int32_t base_c = (t == 0u) ? 36 : ((t == 2u) ? 48 : 60);
        for (uint32_t s = 0; s < 16u; ++s) {
            uint32_t bit = 1u << WK[s];
            if ((keys & bit) && !(ui.keys & bit)) {
                g_save.seq[t].steps[s] = g_save.seq[t].steps[s] ? 0u : scale_note_at(base_c, (int32_t)(s % 10u));
                g_dirty = 1u;
                ui.redraw = 1u;
            }
        }
    } else {
        uint8_t trk = ui.track < 4u ? ui.track : 1u;
        for (k = 0; k < NKEYS; k++) {
            uint32_t bit = 1u << k;
            if ((keys & bit) && !(ui.keys & bit)) {
                int32_t note = 53 + (int32_t)k + 12 * g_save.octave;
                if (note < 24) note = 24;
                if (note > 96) note = 96;
                uint32_t v = touch_vel(k);
                ui.note[k] = (uint8_t)note;
                ui.vel[k] = (uint8_t)v;
                ui.prs[k] = 0u;
                ui.last_key = (int32_t)k;
                aether_engine_note_on(&g_eng, trk, (float)note, (float)v * (1.0f / 127.0f));
                plat_midi_send(0x09u | (uint32_t)(0x90u | trk) << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);
            } else if (!(keys & bit) && (ui.keys & bit)) {
                uint8_t note = ui.note[k];
                ui.prs[k] = 0u;
                aether_engine_note_off(&g_eng, trk);
                plat_midi_send(0x08u | (uint32_t)(0x80u | trk) << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
            } else if ((keys & bit) && touch_pressure(k) != ui.prs[k]) {
                ui.prs[k] = touch_pressure(k);
                aether_engine_set_pressure(&g_eng, trk, (float)ui.prs[k] * (1.0f / 127.0f));
                ui.redraw = 1u;
            }
        }
    }

    /* 14 Physical Panel Buttons */
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit)) continue;

        if (k == B_HOME) {
            if (ui.page == PAGE_MIX) {
                uint8_t mod = (ui.track == 5u) ? 3u : 2u;
                ui.subpage = (uint8_t)((ui.subpage + 1u) % mod);
            } else {
                ui.subpage = 0u;
                ui.page = PAGE_MIX;
            }
        } else if (k == B_EDIT) {
            ui.subpage = (ui.page == PAGE_EXCITER) ? (uint8_t)(ui.subpage ^ 1u) : 0u;
            ui.page = PAGE_EXCITER;
        } else if (k == B_ENV) {
            ui.page = PAGE_RESONATOR;
        } else if (k == B_FX) {
            if (ui.page == PAGE_FX_CLOUDS1) ui.page = PAGE_FX_CLOUDS2;
            else if (ui.page == PAGE_FX_CLOUDS2) ui.page = PAGE_FX_FILTER_DLY;
            else ui.page = PAGE_FX_CLOUDS1;
        } else if (k == B_LFO) {
            ui.page = PAGE_DRIFT;
        } else if (k == B_SEQ) {
            ui.subpage = (ui.page == PAGE_SEQ) ? (uint8_t)(ui.subpage ^ 1u) : 0u;
            ui.page = PAGE_SEQ;
        } else if (k == B_GLO) {
            ui.page = PAGE_GLOBAL;
        } else if (k == B_SEL) {
            ui.track = (uint8_t)((ui.track + 1u) % NUM_SELECT_SLOTS);
            if (ui.track == 5u) { ui.page = PAGE_MIX; ui.subpage = 0u; }
            else if (ui.track == 4u && ui.page == PAGE_MIX) { ui.page = PAGE_FX_CLOUDS1; ui.subpage = 0u; }
            else if (ui.page == PAGE_MIX) { ui.subpage = 0u; }
            app_say("SELECT", TRACK_NAMES[ui.track]);
        } else if (k == B_PLAY) {
            g_seq_playing = (uint8_t)!g_seq_playing;
            if (g_seq_playing) {
                for (int i = 0; i < 4; ++i) g_seq_pos[i] = 0u;
                g_seq_sample_acc = 0u;
            }
            app_say("SEQ", g_seq_playing ? "PLAY" : "STOP");
        } else if (k == B_ARP) {
            g_save.gen_auto = (uint8_t)!g_save.gen_auto;
            g_dirty = 1u;
            app_say("AUTO GEN", g_save.gen_auto ? "ON" : "OFF");
        } else if (k == B_REC) {
            ui.rec_down_ms = plat_ms();
        } else if (k == B_OCTDN) {
            if (g_save.octave > -2) { g_save.octave--; g_dirty = 1u; app_say("OCTAVE", "-"); }
        } else if (k == B_OCTUP) {
            if (g_save.octave < 2)  { g_save.octave++; g_dirty = 1u; app_say("OCTAVE", "+"); }
        } else if (k == B_SAVE) {
            sync_engine_to_save();
            if (plat_store_save(OBJ_SETTINGS, &g_save, sizeof(g_save)) == 0) {
                g_dirty = 0u;
                app_say("SAVED", PRESET_NAMES[g_save.preset]);
            } else {
                app_say("SAVE", "FAILED");
            }
        }
        ui.redraw = 1u;
    }

    /* REC button: short tap = CLOUDS FREEZE toggle; long hold 1.2s = BLE MIDI toggle */
    if (ui.rec_down_ms) {
        if (btn & (1u << B_REC)) {
            if (plat_ms() - ui.rec_down_ms >= 1200u) {
                ui.rec_down_ms = 0u;
                g_save.ble_off = (uint8_t)!g_save.ble_off;
                g_dirty = 1u;
                plat_ble_enable(!g_save.ble_off);
                app_say("BLE MIDI", g_save.ble_off ? "OFF" : "ON");
            }
        } else {
            ui.rec_down_ms = 0u;
            g_eng.clouds.params.freeze = (uint8_t)!g_eng.clouds.params.freeze;
            g_save.clouds.freeze = g_eng.clouds.params.freeze;
            app_say("FREEZE", g_eng.clouds.params.freeze ? "ON" : "OFF");
            ui.redraw = 1u;
        }
    }

    /* 7 Rotary Encoders */
    for (k = 0; k < NE; k++) {
        if ((e = plat_enc((int)k)) == 0) continue;
        ui.redraw = 1u;
        if (k == EN_SELECT) {
            ui.track = (uint8_t)(((int32_t)ui.track + e + (int32_t)NUM_SELECT_SLOTS) % (int32_t)NUM_SELECT_SLOTS);
            if (ui.track == 5u) { ui.page = PAGE_MIX; ui.subpage = 0u; }
            else if (ui.track == 4u && ui.page == PAGE_MIX) { ui.page = PAGE_FX_CLOUDS1; ui.subpage = 0u; }
            else if (ui.page == PAGE_MIX) { ui.subpage = 0u; }
            app_say("SELECT", TRACK_NAMES[ui.track]);
        } else if (k == EN_ALGO) {
            if (ui.track == 5u) {
                /* On 4-TRK MIX, ALGO cycles Mixer view: VOL -> CLD SEND -> MUTE */
                ui.page = PAGE_MIX;
                ui.subpage = (uint8_t)(((int32_t)ui.subpage + e + 3) % 3);
                app_say("MIXER", ui.subpage == 0u ? "VOLUMES" : (ui.subpage == 1u ? "CLD SEND" : "MUTE"));
            } else if (ui.track == 0u) {
                int32_t a = ((int32_t)g_eng.drone.params.algo + e + (int32_t)DRONE_ALGO_COUNT) % (int32_t)DRONE_ALGO_COUNT;
                g_eng.drone.params.algo = (AetherDroneAlgo)a;
                app_say("DRONE", DRONE_ALGO_NAMES[a]);
            } else if (ui.track <= 3u) {
                AetherElemParams *ep = &g_eng.elem[ui.track - 1u].params;
                int32_t m = ((int32_t)ep->model + e + (int32_t)ELEM_RES_COUNT) % (int32_t)ELEM_RES_COUNT;
                ep->model = (AetherElemModel)m;
                app_say(TRACK_NAMES[ui.track], ELEM_MODEL_NAMES[m]);
            } else {
                int32_t m = ((int32_t)g_eng.clouds.params.mode + e + (int32_t)CLOUDS_MODE_COUNT) % (int32_t)CLOUDS_MODE_COUNT;
                g_eng.clouds.params.mode = (AetherCloudsMode)m;
                app_say("CLOUDS", CLOUDS_MODE_NAMES[m]);
            }
            sync_engine_to_save();
            g_dirty = 1u;
        } else if (k == EN_PRESET) {
            int32_t p = ((int32_t)g_save.preset + e + (int32_t)NUM_PRESETS) % (int32_t)NUM_PRESETS;
            apply_factory_preset((uint8_t)p);
            g_dirty = 1u;
            app_say("PRESET", PRESET_NAMES[p]);
        } else {
            edit_knob(k - EN_K1, e);
        }
    }

    if (keys != ui.keys || btn != ui.btn) ui.redraw = 1u;
    ui.keys = keys;
    ui.btn = btn;

    /* LED feedback: lit current page button, REC red when FROZEN, PLAY green when playing, SEQ white keys */
    uint32_t b_led = 0u;
    if (ui.page == PAGE_MIX) b_led |= 1u << B_HOME;
    else if (ui.page == PAGE_EXCITER) b_led |= 1u << B_EDIT;
    else if (ui.page == PAGE_RESONATOR) b_led |= 1u << B_ENV;
    else if (ui.page >= PAGE_FX_CLOUDS1 && ui.page <= PAGE_FX_FILTER_DLY) b_led |= 1u << B_FX;
    else if (ui.page == PAGE_DRIFT) b_led |= 1u << B_LFO;
    else if (ui.page == PAGE_SEQ) b_led |= 1u << B_SEQ;
    else if (ui.page == PAGE_GLOBAL) b_led |= 1u << B_GLO;
    if (g_eng.clouds.params.freeze) b_led |= 1u << B_REC;
    if (g_save.gen_auto)            b_led |= 1u << B_ARP;
    if (g_dirty)                    b_led |= 1u << B_SAVE;
    if (g_seq_playing)              b_led |= 1u << B_PLAY;

    uint32_t k_led = keys;
    if (ui.page == PAGE_SEQ) {
        uint8_t t = ui.track < 4u ? ui.track : 1u;
        k_led = 0u;
        for (uint32_t s = 0; s < 16u; ++s) {
            if (g_save.seq[t].steps[s] || (g_seq_playing && g_seq_pos[t] == s)) {
                k_led |= 1u << WK[s];
            }
        }
    }
    plat_glow(1);
    plat_play_red(0);
    plat_leds(b_led, k_led);
}

void app_input_only(void) { handle_input(); }

/* ----------------------------------------------------- 240x240 TFT UI --- */
static void draw_knob_card(int32_t x, int32_t y, const char *label, const char *val_str, float norm, uint16_t accent) {
    cv_rect(x, y, 56, 56, C_LINE);
    cv_rect(x + 1, y + 1, 54, 54, C_BLACK);
    cv_text(x + 4, y + 4, &FONT_XS, label, C_GRAY);
    cv_text(x + 4, y + 20, &FONT_XS, val_str, C_WHITE);
    /* Horizontal meter bar */
    cv_rect(x + 4, y + 40, 48, 8, C_LINE);
    int32_t fill = (int32_t)(aether_clampf(norm, 0.0f, 1.0f) * 48.0f);
    if (fill > 0) cv_rect(x + 4, y + 40, fill, 8, accent);
}

static void get_knob_info(uint32_t k_idx, const char **lbl, char *val, float *norm) {
    uint8_t t = ui.track < 4u ? ui.track : 1u;
    const AetherElemParams *ep = (t >= 1u && t <= 3u) ? &g_eng.elem[t - 1u].params : &g_eng.elem[0].params;
    val[0] = 0;
    *lbl = "---";
    *norm = 0.0f;

    switch (ui.page) {
    case PAGE_MIX:
        if (ui.track == 5u) {
            static const char *const LV[4] = { "TR1 LV", "TR2 LV", "TR3 LV", "TR4 LV" };
            static const char *const CS[4] = { "TR1 CL", "TR2 CL", "TR3 CL", "TR4 CL" };
            static const char *const MT[4] = { "TR1 MT", "TR2 MT", "TR3 MT", "TR4 MT" };
            if (ui.subpage == 0u) {
                *lbl = LV[k_idx];
                *norm = g_eng.mix[k_idx].volume;
                pct_text(*norm, val);
            } else if (ui.subpage == 1u) {
                *lbl = CS[k_idx];
                *norm = g_eng.mix[k_idx].clouds_send;
                pct_text(*norm, val);
            } else {
                *lbl = MT[k_idx];
                *norm = g_eng.mix[k_idx].mute ? 0.0f : 1.0f;
                text_cat(val, g_eng.mix[k_idx].mute ? "MUTED" : "ON");
            }
        } else if (ui.subpage == 0u) {
            if (k_idx == 0u) { *lbl = "VOL"; *norm = g_eng.mix[t].volume; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "PAN"; *norm = g_eng.mix[t].pan * 0.5f + 0.5f; signed_text((int32_t)(g_eng.mix[t].pan * 50.0f), val); }
            else if (k_idx == 2u) { *lbl = "DLY S"; *norm = g_eng.mix[t].delay_send; pct_text(*norm, val); }
            else { *lbl = "CLD S"; *norm = g_eng.mix[t].clouds_send; pct_text(*norm, val); }
        } else {
            static const char *const LV[4] = { "TR1 LV", "TR2 LV", "TR3 LV", "TR4 LV" };
            *lbl = LV[k_idx];
            *norm = g_eng.mix[k_idx].volume;
            pct_text(*norm, val);
        }
        break;
    case PAGE_EXCITER:
        if (ui.track == 0u) {
            if (k_idx == 0u) { *lbl = "DETUNE"; *norm = g_eng.drone.params.detune; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "HARM"; *norm = g_eng.drone.params.harmonics; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "CUTOFF"; *norm = g_eng.drone.params.cutoff; pct_text(*norm, val); }
            else { *lbl = "DRIFT"; *norm = g_eng.drone.params.drift; pct_text(*norm, val); }
        } else if (ui.subpage == 0u) {
            if (k_idx == 0u) { *lbl = "BOW"; *norm = ep->bow_level; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "BLOW"; *norm = ep->blow_level; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "STRIKE"; *norm = ep->strike_level; pct_text(*norm, val); }
            else { *lbl = "CONTR"; *norm = ep->exciter_envelope_shape; pct_text(*norm, val); }
        } else {
            if (k_idx == 0u) { *lbl = "BOW T"; *norm = ep->bow_timbre; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "BLW T"; *norm = ep->blow_timbre; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "STR T"; *norm = ep->strike_timbre; pct_text(*norm, val); }
            else {
                *lbl = "MALLET";
                *norm = ep->strike_meta;
                text_cat(val, ep->strike_meta < 0.33f ? "FELT" : (ep->strike_meta < 0.66f ? "PLUCK" : "PARTCL"));
            }
        }
        break;
    case PAGE_RESONATOR:
        if (ui.track == 0u) {
            if (k_idx == 0u) { *lbl = "CUTOFF"; *norm = g_eng.drone.params.cutoff; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "DRIFT"; *norm = g_eng.drone.params.drift; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "WIDTH"; *norm = g_eng.drone.params.stereo_width; pct_text(*norm, val); }
            else { *lbl = "HOLD"; *norm = g_eng.drone.params.hold ? 1.0f : 0.0f; text_cat(val, g_eng.drone.params.hold ? "ON" : "KEY"); }
        } else {
            if (k_idx == 0u) { *lbl = "GEOM"; *norm = ep->geometry; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "BRIGHT"; *norm = ep->brightness; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "DAMP"; *norm = ep->damping; pct_text(*norm, val); }
            else { *lbl = "POS"; *norm = ep->position; pct_text(*norm, val); }
        }
        break;
    case PAGE_FX_CLOUDS1:
        if (k_idx == 0u) { *lbl = "POS"; *norm = g_eng.clouds.params.position; pct_text(*norm, val); }
        else if (k_idx == 1u) { *lbl = "SIZE"; *norm = g_eng.clouds.params.size; pct_text(*norm, val); }
        else if (k_idx == 2u) { *lbl = "PITCH"; *norm = (g_eng.clouds.params.pitch + 24.0f) * (1.0f / 48.0f); signed_text((int32_t)g_eng.clouds.params.pitch, val); }
        else { *lbl = "DENS"; *norm = g_eng.clouds.params.density; pct_text(*norm, val); }
        break;
    case PAGE_FX_CLOUDS2:
        if (k_idx == 0u) { *lbl = "TEXTR"; *norm = g_eng.clouds.params.texture; pct_text(*norm, val); }
        else if (k_idx == 1u) { *lbl = "FDBK"; *norm = g_eng.clouds.params.feedback; pct_text(*norm, val); }
        else if (k_idx == 2u) { *lbl = "REVERB"; *norm = g_eng.clouds.params.reverb; pct_text(*norm, val); }
        else { *lbl = "MIX"; *norm = g_eng.clouds.params.dry_wet; pct_text(*norm, val); }
        break;
    case PAGE_FX_FILTER_DLY:
        if (k_idx == 0u) { *lbl = "CUTOFF"; *norm = g_eng.master.filter_cutoff; pct_text(*norm, val); }
        else if (k_idx == 1u) { *lbl = "RESO"; *norm = g_eng.master.filter_reso; pct_text(*norm, val); }
        else if (k_idx == 2u) { *lbl = "DLY T"; *norm = g_eng.master.delay_time; pct_text(*norm, val); }
        else { *lbl = "DLY FB"; *norm = g_eng.master.delay_feedback; pct_text(*norm, val); }
        break;
    case PAGE_DRIFT:
        if (k_idx == 0u) { *lbl = "BPM"; *norm = (float)(g_save.bpm - 40u) * (1.0f / 120.0f); int_text(g_save.bpm, val); }
        else if (k_idx == 1u) { *lbl = "DRIFT"; *norm = g_eng.drone.params.drift; pct_text(*norm, val); }
        else if (k_idx == 2u) { *lbl = "CLD Q"; *norm = (float)g_eng.clouds.params.quality * 0.33f; text_cat(val, CLOUDS_QUAL_NAMES[g_eng.clouds.params.quality]); }
        else { *lbl = "MORPH"; *norm = g_eng.master.filter_morph; text_cat(val, *norm < 0.33f ? "LP" : (*norm < 0.66f ? "BP" : "HP")); }
        break;
    case PAGE_SEQ:
        if (ui.subpage == 0u) {
            if (k_idx == 0u) { *lbl = "BPM"; *norm = (float)(g_save.bpm - 40u) * (1.0f / 120.0f); int_text(g_save.bpm, val); }
            else if (k_idx == 1u) { *lbl = "PROB"; *norm = (float)g_save.seq[t].prob * 0.01f; int_text(g_save.seq[t].prob, val); text_cat(val, "%"); }
            else if (k_idx == 2u) { *lbl = "STEPS"; *norm = (float)g_save.seq[t].length * (1.0f / 16.0f); int_text(g_save.seq[t].length, val); }
            else { *lbl = "SEED"; *norm = 0.5f; text_cat(val, "TURN"); }
        } else {
            if (k_idx == 0u) { *lbl = "ROOT"; *norm = (float)g_save.seq_root * (1.0f / 11.0f); text_cat(val, ROOT_NAMES[g_save.seq_root % 12u]); }
            else if (k_idx == 1u) { *lbl = "SCALE"; *norm = (float)g_save.seq_scale * (1.0f / (float)(NUM_SCALES - 1u)); text_cat(val, SCALES[g_save.seq_scale % NUM_SCALES].name); }
            else if (k_idx == 2u) { *lbl = "P-RND"; *norm = (float)g_save.seq[t].pitch_rnd * 0.01f; int_text(g_save.seq[t].pitch_rnd, val); text_cat(val, "%"); }
            else { *lbl = "RANGE"; *norm = (float)(g_save.seq[t].pitch_mode & 3u) * 0.333f; text_cat(val, PITCH_MODE_NAMES[g_save.seq[t].pitch_mode & 3u]); }
        }
        break;
    case PAGE_GLOBAL:
        if (k_idx == 0u) { *lbl = "THEME"; *norm = (float)g_save.theme * 0.25f; text_cat(val, PALETTES[g_save.theme % NPALETTES].name); }
        else if (k_idx == 1u) { *lbl = "DRN H"; *norm = g_eng.drone.params.hold ? 1.0f : 0.0f; text_cat(val, g_eng.drone.params.hold ? "ON" : "OFF"); }
        else if (k_idx == 2u) { *lbl = "DLY TN"; *norm = g_eng.master.delay_tone; pct_text(*norm, val); }
        else { *lbl = "DLY MX"; *norm = g_eng.master.delay_mix; pct_text(*norm, val); }
        break;
    default:
        break;
    }
}

static void draw_screen(void) {
    static const uint16_t TRK_COL[NUM_SELECT_SLOTS] = {
        RGB(90, 210, 240),  /* TR1 Drone: Cyan */
        RGB(250, 180, 70),  /* TR2 Elm-A: Amber */
        RGB(110, 230, 140), /* TR3 Elm-B: Mint */
        RGB(210, 140, 250), /* TR4 Elm-C: Lavender */
        RGB(255, 110, 110), /* Master FX: Coral */
        RGB(240, 240, 120)  /* 4-TRK MIX: Warm Yellow */
    };
    static const char *const PAGE_TITLE[PAGE_COUNT] = {
        "MIXER", "EXCITER", "RESONATOR", "CLOUDS 1/3", "CLOUDS 2/3", "FILTER/DLY", "DRIFT/QUAL", "SEQUENCER", "GLOBAL"
    };
    char t[32];
    uint32_t now = plat_ms();
    uint32_t vol_pct = plat_master() * 100u / 4096u;
    uint16_t accent = TRK_COL[ui.track % NUM_SELECT_SLOTS];

    /* Band 1 (0..32): Header */
    cv_begin(240, 32, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(8, 6, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 6, &FONT_B, ui.msg[1], accent);
    } else {
        cv_text(8, 6, &FONT_B, APP_NAME, C_WHITE);
        if (g_eng.clouds.params.freeze) {
            cv_rect(126, 6, 42, 18, RGB(210, 50, 50));
            cv_text(132, 9, &FONT_XS, "FRZ", C_WHITE);
        } else if (g_seq_playing) {
            cv_rect(126, 6, 42, 18, RGB(40, 150, 80));
            cv_text(130, 9, &FONT_XS, "PLAY", C_WHITE);
        }
        int_text((int32_t)vol_pct, t);
        text_cat(t, "%");
        cv_text(192, 9, &FONT_XS, t, C_HI);
    }
    cv_rect(0, 30, 240, 2, C_LINE);
    cv_blit(0, 0);

    /* Band 2 (32..96): Active Track, Model/Preset, 4-Track Live Meters */
    cv_begin(240, 64, C_BLACK);
    cv_rect(6, 4, 98, 22, accent);
    cv_text(12, 9, &FONT_XS, TRACK_NAMES[ui.track], C_BLACK);

    if (ui.page == PAGE_SEQ) {
        cv_text(112, 6, &FONT_XS, ui.subpage == 0u ? "SEQ 1/2" : "SEQ 2/2", C_WHITE);
    } else {
        cv_text(112, 6, &FONT_XS, PAGE_TITLE[ui.page], C_WHITE);
    }
    if (ui.track == 0u)      cv_text(112, 20, &FONT_XS, DRONE_ALGO_NAMES[g_eng.drone.params.algo], C_GRAY);
    else if (ui.track <= 3u) cv_text(112, 20, &FONT_XS, ELEM_MODEL_NAMES[g_eng.elem[ui.track - 1u].params.model], C_GRAY);
    else if (ui.track == 4u) cv_text(112, 20, &FONT_XS, CLOUDS_MODE_NAMES[g_eng.clouds.params.mode], C_GRAY);
    else                     cv_text(112, 20, &FONT_XS, ui.subpage == 0u ? "ALL VOL" : (ui.subpage == 1u ? "CLD SEND" : "MUTE"), C_GRAY);

    /* Preset & 4-Track Live Peak Bars */
    cv_text(6, 36, &FONT_XS, PRESET_NAMES[g_save.preset], C_AMB);
    for (uint32_t i = 0; i < 4u; ++i) {
        int32_t bx = 112 + (int32_t)i * 31;
        int32_t mh = (int32_t)(aether_clampf(g_eng.track_peak[i] * 2.2f, 0.0f, 1.0f) * 20.0f);
        cv_rect(bx, 36, 24, 20, C_LINE);
        if (mh > 0) cv_rect(bx + 2, 56 - mh, 20, mh, TRK_COL[i]);
        if (i == ui.track) cv_rect(bx, 58, 24, 2, C_WHITE);
    }
    cv_blit(0, 32);

    /* Band 3 (96..160): K1..K4 Parameter Cards */
    cv_begin(240, 64, C_BLACK);
    for (uint32_t k = 0; k < 4u; ++k) {
        const char *lbl;
        float norm;
        get_knob_info(k, &lbl, t, &norm);
        draw_knob_card(4 + (int32_t)k * 59, 4, lbl, t, norm, accent);
    }
    cv_blit(0, 96);

    /* Band 4 (160..212): Context Strip (SEQ steps / GLO diagnostics / 27-Key Touch Strip) */
    cv_begin(240, 52, C_BLACK);
    if (ui.page == PAGE_SEQ) {
        uint8_t tr = ui.track < 4u ? ui.track : 1u;
        char sq_hdr[36] = "";
        text_cat(sq_hdr, ROOT_NAMES[g_save.seq_root % 12u]);
        text_cat(sq_hdr, " ");
        text_cat(sq_hdr, SCALES[g_save.seq_scale % NUM_SCALES].name);
        text_cat(sq_hdr, "  RND ");
        int_text(g_save.seq[tr].pitch_rnd, t);
        text_cat(sq_hdr, t);
        text_cat(sq_hdr, "% ");
        text_cat(sq_hdr, PITCH_MODE_NAMES[g_save.seq[tr].pitch_mode & 3u]);
        cv_text(6, 2, &FONT_XS, sq_hdr, C_GRAY);
        for (uint32_t s = 0; s < 16u; ++s) {
            int32_t sx = 4 + (int32_t)s * 14 + (s / 4u) * 2;
            uint16_t col = C_LINE;
            if (s >= g_save.seq[tr].length) col = RGB(24, 24, 28);
            else if (g_seq_playing && g_seq_pos[tr] == s) col = C_WHITE;
            else if (g_save.seq[tr].steps[s]) col = accent;
            cv_rect(sx, 20, 12, 24, col);
        }
    } else if (ui.page == PAGE_GLOBAL) {
        char cpu_s[24] = "CPU ";
        int_text((int32_t)plat_cpu_pct(), t);
        text_cat(cpu_s, t);
        text_cat(cpu_s, "%  ");
        text_cat(cpu_s, (g_two_cores && !g_fallback_active) ? "DUAL 360MHZ" : "1-CORE 16M");
        cv_text(6, 4, &FONT_XS, cpu_s, C_HI);

        char xr_s[28] = "XRUN ";
        int_text((int32_t)plat_xruns(), t);
        text_cat(xr_s, t);
        text_cat(xr_s, "  BLE ");
        text_cat(xr_s, g_save.ble_off ? "OFF" : (plat_ble_connected() ? "LINK" : "RDY"));
        cv_text(6, 22, &FONT_XS, xr_s, C_GRAY);
    } else {
        static const uint8_t WK[16] = PLAT_WHITE_KEYS;
        static const uint8_t BK[11] = PLAT_BLACK_KEYS;
        static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};
        for (uint32_t i = 0; i < 16u; ++i) {
            uint8_t k = WK[i];
            int on = (ui.keys >> k) & 1u;
            cv_rect(8 + (int32_t)i * 14, 18, 12, 28, on ? accent : C_DIM);
            if (on && ui.prs[k]) {
                int32_t ph = (int32_t)ui.prs[k] * 28 / 127;
                cv_rect(10 + (int32_t)i * 14, 46 - ph, 8, ph, C_WHITE);
            }
        }
        for (uint32_t i = 0; i < 11u; ++i) {
            uint8_t k = BK[i];
            int on = (ui.keys >> k) & 1u;
            cv_rect(8 + (int32_t)AT[i] * 14 + 8, 4, 10, 18, on ? C_WHITE : C_LINE);
        }
    }
    cv_blit(0, 160);

    /* Band 5 (212..240): Footer */
    cv_begin(240, 28, C_BLACK);
    cv_rect(0, 0, 240, 2, C_LINE);
    cv_text(6, 8, &FONT_XS, "REC:FREEZE  SEL:TRK  FX:CLOUDS", C_GRAY);
    cv_blit(0, 212);
}

void app_ui_init(void) {
    palette_set(g_save.theme);
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.track = 1u; /* Start focused on Track 2 Elements A */
    ui.page = PAGE_FX_CLOUDS1;
    ui.redraw = 1u;
}

void app_frame(void) {
    static uint32_t last_meter_ms;
    uint32_t now = plat_ms();
    handle_input();
    ann_tick(now);

    if (ui.msg_until && now >= ui.msg_until) {
        ui.msg_until = 0u;
        ui.redraw = 1u;
    }
    /* Refresh live track meters ~10 fps (saves SPI DMA bus for audio!) */
    if (now - last_meter_ms >= 100u) {
        last_meter_ms = now;
        ui.redraw = 1u;
    }
    if (ui.redraw) {
        ui.redraw = 0u;
        draw_screen();
    }
}

/* ------------------------------------------------------------ Companion --- */
int app_file_busy(void) { return g_seq_playing ? 1 : 0; }

void app_file_changed(uint32_t obj) {
    if (obj != OBJ_SETTINGS) return;
    state_load();
    g_dirty = 0u;
    ui.redraw = 1u;
}

/* -------------------------------------------------------- Host Test Hook --- */
#ifdef PLAT_HOST
int app_expect(const char *what, int *got) {
    if (!strcmp(what, "track"))      *got = (int)ui.track;
    else if (!strcmp(what, "page"))  *got = (int)ui.page;
    else if (!strcmp(what, "preset"))*got = (int)g_save.preset;
    else if (!strcmp(what, "freeze"))*got = (int)g_eng.clouds.params.freeze;
    else if (!strcmp(what, "play"))  *got = (int)g_seq_playing;
    else if (!strcmp(what, "dirty")) *got = (int)g_dirty;
    else if (!strcmp(what, "bpm"))   *got = (int)g_save.bpm;
    else if (!strcmp(what, "octave"))*got = (int)g_save.octave;
    else if (!strcmp(what, "two_cores")) *got = (int)g_two_cores;
    else if (!strcmp(what, "clouds_pos")) *got = (int)(g_eng.clouds.params.position * 100.0f + 0.5f);
    else return 0;
    return 1;
}
#endif
