/* SPDX-License-Identifier: MIT
 * AETHER-1 v2.0 — M-VAVE FM-1 4-Track Ambient Synthesizer Firmware
 * Track 1: Harmonic/FM/Fold Ambient Drone
 * Tracks 2..4: Mutable Instruments Rings-inspired 4-Voice Polyphonic Resonators
 *              (Base Setup: TR2 STRING, TR3 MEMBRANE, TR4 SYMPATHETIC)
 * Master Bus: Global Morphing SVF + Stereo Ping-Pong Delay + Mutable Instruments Clouds + 2-Slot LFO Mod Matrix
 *
 * Built on fm1-base (MPL-2.0): Dual-core 360 MHz DSP, 240x240 RGB565 TFT, 7 Encoders, 14 Buttons, 27 Keys (APP_TOUCH). */

#include "fastmath.h"
#include "dsp/aether_engine.h"

/* ---------------------------------------------------------- Engine & Pool --- */
static AetherEngine g_eng PLAT_POOL;          /* ~304 KB in .pool / packed SRAM */
static float g_dsp_l[AETHER_MAX_BLOCK];
static float g_dsp_r[AETHER_MAX_BLOCK];
static float g_prev_l, g_prev_r;
static float g_master_smooth;
static uint8_t g_two_cores;
static volatile uint8_t g_fallback_active;

/* --------------------------------------------------------- Pages & Names --- */
enum {
    PAGE_MIX = 0,       /* HOME: Per-track channel strip / 4-TRK MIX */
    PAGE_RINGS,         /* EDIT: Rings Core (STRUCT/BRIGHT/DAMP/POS) or Drone Core */
    PAGE_VOICE,         /* ENV:  Rings Voice (MODEL/POLY/EXCITE/DETUNE) or Drone Setup */
    PAGE_FX_CLOUDS1,    /* FX 1: Clouds Position/Size/Pitch/Density */
    PAGE_FX_CLOUDS2,    /* FX 2: Clouds Texture/Feedback/Reverb/DryWet */
    PAGE_FX_FILTER_DLY, /* FX 3: Master Cutoff/Reso/Delay Time/Delay FB */
    PAGE_FX_MODE,       /* FX 4: Clouds Mode/Quality/Filter Morph/Delay Mix */
    PAGE_LFO,           /* LFO:  1/2 Basic LFO (SLOT/RATE/SHAPE/DEPTH) | 2/2 Mod Matrix (SLOT/TRK/DEST/DEPTH) */
    PAGE_SEQ,           /* SEQ:  1/2 Rhythm | 2/2 Scale & Real-Time Pitch Randomizer */
    PAGE_GLOBAL,        /* GLO:  Theme/Drone Hold/Delay Tone/Init Base + CPU/XRUN diagnostics */
    PAGE_COUNT
};

#define NUM_SELECT_SLOTS 6u
static const char *const TRACK_NAMES[NUM_SELECT_SLOTS] = {
    "TR1 DRONE", "TR2 STRING", "TR3 MEMBRA", "TR4 SYMPAT", "MASTER FX", "4-TRK MIX"
};
static const char *const DRONE_ALGO_NAMES[DRONE_ALGO_COUNT] = {
    "HARM PAD", "5TH ORGAN", "SOFT FM", "WARM FOLD"
};
static const char *const RINGS_MODEL_NAMES[RINGS_MODEL_COUNT] = {
    "STRING", "MEMBRANE", "SYMPATH"
};
static const char *const CLOUDS_MODE_NAMES[CLOUDS_MODE_COUNT] = {
    "GRANULAR", "LOOP DLY", "STRETCH"
};
static const char *const CLOUDS_QUAL_NAMES[CLOUDS_QUAL_COUNT] = {
    "16B ST", "16B MO", "8B ST", "8B MO"
};
static const char *const LFO_SHAPE_NAMES[LFO_SHAPE_COUNT] = {
    "SINE", "TRI", "SAW", "RND", "SMOOTH", "DRIFT"
};
static const char *const LFO_TRK_NAMES[LFO_TRK_COUNT] = {
    "OFF", "TR1 DRN", "TR2 STR", "TR3 MEM", "TR4 SYM", "MASTER"
};
static const char *const LFO_TRK_SHORT[LFO_TRK_COUNT] = {
    "OFF", "TR1", "TR2", "TR3", "TR4", "MST"
};

#define NUM_SCALES 14u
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
    { "AEOLIAN",  7u, { 0, 2, 3, 5, 7,  8, 10 } },
    { "PHRYGIAN", 7u, { 0, 1, 3, 5, 7,  8, 10 } },
    { "MIXOLYD",  7u, { 0, 2, 4, 5, 7,  9, 10 } },
    { "MAJOR",    7u, { 0, 2, 4, 5, 7,  9, 11 } },
    { "HIRAJOSH", 5u, { 0, 2, 3, 7, 8,  0, 0 } },
    { "IN-SEN",   5u, { 0, 1, 5, 7, 10, 0, 0 } },
    { "IWATO",    5u, { 0, 1, 5, 6, 10, 0, 0 } },
    { "PELOG",    5u, { 0, 1, 3, 7, 8,  0, 0 } },
    { "SUS4 5TH", 4u, { 0, 5, 7, 10, 0, 0, 0 } },
    { "WHOLE TN", 6u, { 0, 2, 4, 6, 8, 10, 0 } }
};
static const char *const ROOT_NAMES[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};
static const char *const PITCH_MODE_NAMES[4] = {
    "WALK", "1 OCT", "2 OCT", "3 OCT"
};

/* ----------------------------------------------------- Persistent State --- */
#define AETHER_MAGIC 0x41455434u /* "AET4" (v2.1 4-Slot LFO Matrix + TR4 -1 Octave) */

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
    uint8_t theme;          /* 0..4 */
    uint8_t ble_off;        /* 0 = BLE on, 1 = off */
    uint8_t bpm;            /* 40..160 */
    uint8_t gen_auto;       /* B_ARP generative auto-trigger */
    uint8_t seq_root;       /* 0..11 (C..B) */
    uint8_t seq_scale;      /* 0..NUM_SCALES-1 */
    uint8_t reserved;
    AetherDroneParams drone;
    AetherRingsParams rings[3];
    AetherLfoParams lfo[AETHER_NUM_LFOS];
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
    uint8_t track;          /* 0..3 tracks, 4 = master, 5 = 4-TRK MIX */
    uint8_t page;           /* PAGE_* */
    uint8_t subpage;        /* Subpage toggle for HOME / EDIT / LFO / SEQ */
    uint8_t lfo_slot;       /* Active LFO slot being edited (0 = LFO 1, 1 = LFO 2) */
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

static void hz_text(float hz, char *b) {
    int32_t tenths = (int32_t)(hz * 10.0f + 0.5f);
    if (tenths < 1) tenths = 1;
    int_text(tenths / 10, b);
    text_cat(b, ".");
    char d[4];
    int_text(tenths % 10, d);
    text_cat(b, d);
    text_cat(b, "Hz");
}

static uint8_t lfo_param_count(uint8_t target_track) {
    if (target_track == LFO_TRK_DRONE) return 5u;
    if (target_track >= LFO_TRK_TR2 && target_track <= LFO_TRK_TR4) return 6u;
    if (target_track == LFO_TRK_MASTER) return 6u;
    return 1u;
}

static const char *lfo_param_name(uint8_t target_track, uint8_t p) {
    static const char *const P_DRONE[5] = { "CUTOFF", "HARM", "DETUNE", "LEVEL", "PAN" };
    static const char *const P_RINGS[6] = { "STRUCT", "BRIGHT", "DAMP", "POS", "LEVEL", "PAN" };
    static const char *const P_MAST[6]  = { "FLTCUT", "CLDPOS", "CLDSIZ", "CLDTEX", "CLDMIX", "DLY FB" };
    if (target_track == LFO_TRK_DRONE) return P_DRONE[p % 5u];
    if (target_track >= LFO_TRK_TR2 && target_track <= LFO_TRK_TR4) return P_RINGS[p % 6u];
    if (target_track == LFO_TRK_MASTER) return P_MAST[p % 6u];
    return "NONE";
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
        static const int8_t STEPS[4] = { -2, -1, 1, 2 };
        int32_t span = cnt * 2;
        int32_t next = (int32_t)g_seq_walk[t] + (int32_t)STEPS[aether_rng_u32(&g_seq_rng) & 3u];
        if (next < 0) next = -next;
        if (next >= span) next = span * 2 - 2 - next;
        if (next < 0) next = 0;
        g_seq_walk[t] = (int8_t)next;
        return scale_note_at(base_c, next);
    }
    int32_t octs = (int32_t)mode;
    if (mode == 3u && base_c >= 60) base_c = 48;
    int32_t deg = (int32_t)(aether_rng_u32(&g_seq_rng) % (uint32_t)(cnt * octs));
    return scale_note_at(base_c, deg);
}

/* ---------------------------------------------------------- Base Setup --- */
static void seq_load_base_defaults(void) {
    aether_memset(g_save.seq, 0u, sizeof(g_save.seq));
    g_save.seq_root = 9u;  /* A */
    g_save.seq_scale = 2u; /* DORIAN */

    /* TR1 Drone: slow 16-step root anchor */
    g_save.seq[0].length = 16u;
    g_save.seq[0].prob = 100u;
    g_save.seq[0].pitch_rnd = 0u;
    g_save.seq[0].pitch_mode = 0u;
    g_save.seq[0].steps[0] = 45u;  /* A2 */
    g_save.seq[0].steps[8] = 41u;  /* F2 */

    /* TR2 Rings String: 13-step polyrhythmic plucked melody */
    g_save.seq[1].length = 13u;
    g_save.seq[1].prob = 75u;
    g_save.seq[1].pitch_rnd = 35u;
    g_save.seq[1].pitch_mode = 0u; /* WALK */
    g_save.seq[1].steps[0] = 69u;
    g_save.seq[1].steps[5] = 76u;
    g_save.seq[1].steps[9] = 72u;

    /* TR3 Rings Membrane: 15-step warm woody marimba/membrane pulse */
    g_save.seq[2].length = 15u;
    g_save.seq[2].prob = 70u;
    g_save.seq[2].pitch_rnd = 25u;
    g_save.seq[2].pitch_mode = 0u; /* WALK */
    g_save.seq[2].steps[2] = 57u;
    g_save.seq[2].steps[7] = 60u;
    g_save.seq[2].steps[11] = 64u;

    /* TR4 Rings Sympathetic: 11-step ethereal chord shimmer */
    g_save.seq[3].length = 11u;
    g_save.seq[3].prob = 72u;
    g_save.seq[3].pitch_rnd = 40u;
    g_save.seq[3].pitch_mode = 2u; /* 2 OCT */
    g_save.seq[3].steps[3] = 64u;
    g_save.seq[3].steps[8] = 71u;
}

static void sync_engine_to_save(void) {
    g_save.drone = g_eng.drone.params;
    for (int i = 0; i < 3; ++i) g_save.rings[i] = g_eng.rings[i].params;
    for (int i = 0; i < (int)AETHER_NUM_LFOS; ++i) g_save.lfo[i] = g_eng.lfo[i];
    for (int i = 0; i < 4; ++i) g_save.mix[i] = g_eng.mix[i];
    g_save.master = g_eng.master;
    g_save.clouds = g_eng.clouds.params;
}

static void sync_save_to_engine(void) {
    g_eng.drone.params = g_save.drone;
    for (int i = 0; i < 3; ++i) g_eng.rings[i].params = g_save.rings[i];
    for (int i = 0; i < (int)AETHER_NUM_LFOS; ++i) g_eng.lfo[i] = g_save.lfo[i];
    for (int i = 0; i < 4; ++i) g_eng.mix[i] = g_save.mix[i];
    g_eng.master = g_save.master;
    g_eng.clouds.params = g_save.clouds;
}

static void state_defaults(void) {
    aether_memset(&g_save, 0u, sizeof(g_save));
    g_save.magic = AETHER_MAGIC;
    g_save.octave = 0;
    g_save.theme = 2u; /* CYAN ambient theme */
    g_save.ble_off = 0u;
    g_save.bpm = 68u;
    g_save.gen_auto = 0u;
    aether_engine_load_base(&g_eng);
    seq_load_base_defaults();
    sync_engine_to_save();
}

static void state_load(void) {
    if (plat_store_load(OBJ_SETTINGS, &g_save, sizeof(g_save)) == (int)sizeof(g_save) &&
        g_save.magic == AETHER_MAGIC &&
        g_save.octave >= -2 && g_save.octave <= 2 &&
        g_save.bpm >= 40u && g_save.bpm <= 160u &&
        g_save.seq_root < 12u && g_save.seq_scale < NUM_SCALES) {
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
            g_gen_countdown = 52000u + (aether_rng_u32(&g_seq_rng) % 98000u);
        } else {
            g_gen_countdown -= out_frames;
        }
    }

    if (!g_seq_playing) return;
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
    /* 1) Process MIDI, Sequencer, and 2-Slot LFO Matrix before spawning Core 1 */
    handle_midi_in();
    tick_sequencer(n);

    uint32_t dsp_frames = (n + 1u) >> 1;
    if (dsp_frames > AETHER_MAX_BLOCK) dsp_frames = AETHER_MAX_BLOCK;
    aether_engine_tick_lfos(&g_eng, dsp_frames);

    /* 2) TRUE 50/50 DUAL-CORE OVERLAP:
     *    - Core 1 renders 3x 4-Voice Polyphonic Rings (Tracks 2..4)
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

    /* 3) Exact 2:1 midpoint upsample (22.05 kHz -> 44.1 kHz Q23) */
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

static uint8_t cycle_poly(uint8_t cur, int32_t d) {
    int32_t idx = (cur <= 1u) ? 0 : ((cur == 2u) ? 1 : 2);
    idx = (idx + d + 3) % 3;
    return (idx == 0) ? 1u : ((idx == 1) ? 2u : 4u);
}

static void edit_knob(uint32_t k_idx, int32_t d) {
    uint8_t t = ui.track < 4u ? ui.track : 1u;
    AetherRingsParams *rp = (t >= 1u && t <= 3u) ? &g_eng.rings[t - 1u].params : &g_eng.rings[0].params;

    switch (ui.page) {
    case PAGE_MIX:
        if (ui.track == 5u) {
            if (ui.subpage == 0u) {
                step_float(&g_eng.mix[k_idx].volume, d, 0.03f, 0.0f, 1.0f);
            } else if (ui.subpage == 1u) {
                step_float(&g_eng.mix[k_idx].clouds_send, d, 0.04f, 0.0f, 1.0f);
            } else {
                g_eng.mix[k_idx].mute = (uint8_t)!g_eng.mix[k_idx].mute;
                g_dirty = 1u;
            }
        } else if (ui.subpage == 0u) {
            if (k_idx == 0u) step_float(&g_eng.mix[t].volume, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&g_eng.mix[t].pan, d, 0.08f, -1.0f, 1.0f);
            else if (k_idx == 2u) step_float(&g_eng.mix[t].delay_send, d, 0.04f, 0.0f, 1.0f);
            else step_float(&g_eng.mix[t].clouds_send, d, 0.04f, 0.0f, 1.0f);
        } else {
            step_float(&g_eng.mix[k_idx].volume, d, 0.03f, 0.0f, 1.0f);
        }
        break;

    case PAGE_RINGS:
        if (ui.track == 0u) {
            if (k_idx == 0u) step_float(&g_eng.drone.params.detune, d, 0.04f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&g_eng.drone.params.harmonics, d, 0.04f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&g_eng.drone.params.cutoff, d, 0.04f, 0.05f, 1.0f);
            else step_float(&g_eng.drone.params.drift, d, 0.04f, 0.0f, 1.0f);
        } else if (ui.subpage == 0u) {
            /* Iconic 4 Rings knobs: STRUCTURE / BRIGHTNESS / DAMPING / POSITION */
            if (k_idx == 0u) step_float(&rp->structure, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 1u) step_float(&rp->brightness, d, 0.03f, 0.0f, 1.0f);
            else if (k_idx == 2u) step_float(&rp->damping, d, 0.03f, 0.05f, 0.98f);
            else step_float(&rp->position, d, 0.03f, 0.02f, 0.98f);
        } else {
            /* Rings Voice Setup: MODEL / POLYPHONY (1/2/4) / EXCITE / DETUNE */
            if (k_idx == 0u) {
                int32_t m = ((int32_t)rp->model + d + (int32_t)RINGS_MODEL_COUNT) % (int32_t)RINGS_MODEL_COUNT;
                rp->model = (AetherRingsModel)m;
                g_dirty = 1u;
                app_say(TRACK_NAMES[t], RINGS_MODEL_NAMES[m]);
            } else if (k_idx == 1u) {
                rp->polyphony = cycle_poly(rp->polyphony, d);
                g_dirty = 1u;
            } else if (k_idx == 2u) {
                step_float(&rp->exciter_tone, d, 0.04f, 0.0f, 1.0f);
            } else {
                step_float(&rp->detune, d, 0.04f, 0.0f, 1.0f);
            }
        }
        break;

    case PAGE_VOICE:
        if (ui.track == 0u) {
            if (k_idx == 0u) {
                int32_t a = ((int32_t)g_eng.drone.params.algo + d + (int32_t)DRONE_ALGO_COUNT) % (int32_t)DRONE_ALGO_COUNT;
                g_eng.drone.params.algo = (AetherDroneAlgo)a;
                g_dirty = 1u;
                app_say("DRONE", DRONE_ALGO_NAMES[a]);
            } else if (k_idx == 1u) {
                step_float(&g_eng.drone.params.cutoff, d, 0.04f, 0.05f, 1.0f);
            } else if (k_idx == 2u) {
                step_float(&g_eng.drone.params.stereo_width, d, 0.05f, 0.0f, 1.0f);
            } else {
                g_eng.drone.params.hold = (uint8_t)!g_eng.drone.params.hold;
                g_dirty = 1u;
            }
        } else {
            if (k_idx == 0u) {
                int32_t m = ((int32_t)rp->model + d + (int32_t)RINGS_MODEL_COUNT) % (int32_t)RINGS_MODEL_COUNT;
                rp->model = (AetherRingsModel)m;
                g_dirty = 1u;
                app_say(TRACK_NAMES[t], RINGS_MODEL_NAMES[m]);
            } else if (k_idx == 1u) {
                rp->polyphony = cycle_poly(rp->polyphony, d);
                g_dirty = 1u;
            } else if (k_idx == 2u) {
                step_float(&rp->exciter_tone, d, 0.04f, 0.0f, 1.0f);
            } else {
                step_float(&rp->detune, d, 0.04f, 0.0f, 1.0f);
            }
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

    case PAGE_FX_MODE:
        if (k_idx == 0u) {
            int32_t m = ((int32_t)g_eng.clouds.params.mode + d + (int32_t)CLOUDS_MODE_COUNT) % (int32_t)CLOUDS_MODE_COUNT;
            g_eng.clouds.params.mode = (AetherCloudsMode)m;
            g_dirty = 1u;
            app_say("CLOUDS", CLOUDS_MODE_NAMES[m]);
        } else if (k_idx == 1u) {
            int32_t q = ((int32_t)g_eng.clouds.params.quality + d + (int32_t)CLOUDS_QUAL_COUNT) % (int32_t)CLOUDS_QUAL_COUNT;
            g_eng.clouds.params.quality = (AetherCloudsQuality)q;
            g_dirty = 1u;
        } else if (k_idx == 2u) {
            step_float(&g_eng.master.filter_morph, d, 0.05f, 0.0f, 1.0f);
        } else {
            step_float(&g_eng.master.delay_mix, d, 0.04f, 0.0f, 1.0f);
        }
        break;

    case PAGE_LFO: {
        AetherLfoParams *lp = &g_eng.lfo[ui.lfo_slot & 3u];
        if (k_idx == 0u) {
            static const char *const SL[4] = { "SLOT 1", "SLOT 2", "SLOT 3", "SLOT 4" };
            ui.lfo_slot = (uint8_t)(((int32_t)ui.lfo_slot + d + (int32_t)AETHER_NUM_LFOS) % (int32_t)AETHER_NUM_LFOS);
            app_say("LFO", SL[ui.lfo_slot & 3u]);
        } else if (ui.subpage == 0u) {
            /* LFO 1/2: Basic LFO Setup (SLOT / RATE / SHAPE / DEPTH) */
            if (k_idx == 1u) {
                step_float(&lp->rate, d, 0.03f, 0.0f, 1.0f);
            } else if (k_idx == 2u) {
                int32_t s = ((int32_t)lp->shape + d + (int32_t)LFO_SHAPE_COUNT) % (int32_t)LFO_SHAPE_COUNT;
                lp->shape = (uint8_t)s;
                g_dirty = 1u;
            } else {
                step_float(&lp->depth, d, 0.04f, 0.0f, 1.0f);
            }
        } else {
            /* LFO 2/2: Modulation Routing Matrix (SLOT / TARGET TRK / DEST PARAM / DEPTH) */
            if (k_idx == 1u) {
                int32_t tt = ((int32_t)lp->target_track + d + (int32_t)LFO_TRK_COUNT) % (int32_t)LFO_TRK_COUNT;
                lp->target_track = (uint8_t)tt;
                lp->target_param %= lfo_param_count(lp->target_track);
                g_dirty = 1u;
                app_say("LFO TRK", LFO_TRK_NAMES[tt]);
            } else if (k_idx == 2u) {
                uint8_t cnt = lfo_param_count(lp->target_track);
                int32_t tp = ((int32_t)lp->target_param + d + (int32_t)cnt) % (int32_t)cnt;
                lp->target_param = (uint8_t)tp;
                g_dirty = 1u;
                app_say("LFO DST", lfo_param_name(lp->target_track, lp->target_param));
            } else {
                step_float(&lp->depth, d, 0.04f, 0.0f, 1.0f);
            }
        }
        break;
    }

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
            /* K4 on GLO: Reset cleanly back to Base Setup */
            aether_engine_load_base(&g_eng);
            seq_load_base_defaults();
            g_dirty = 1u;
            app_say("BASE", "RESET");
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
            } else if (keys & bit) {
                uint32_t p = touch_pressure(k);
                if (p != ui.prs[k]) {
                    ui.prs[k] = (uint8_t)p;
                    aether_engine_set_pressure(&g_eng, trk, (float)p * (1.0f / 127.0f));
                }
            }
        }
    }

    /* 14 Panel Buttons */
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
            ui.subpage = (ui.page == PAGE_RINGS) ? (uint8_t)(ui.subpage ^ 1u) : 0u;
            ui.page = PAGE_RINGS;
        } else if (k == B_ENV) {
            ui.subpage = 0u;
            ui.page = PAGE_VOICE;
        } else if (k == B_FX) {
            if (ui.page == PAGE_FX_CLOUDS1) ui.page = PAGE_FX_CLOUDS2;
            else if (ui.page == PAGE_FX_CLOUDS2) ui.page = PAGE_FX_FILTER_DLY;
            else if (ui.page == PAGE_FX_FILTER_DLY) ui.page = PAGE_FX_MODE;
            else ui.page = PAGE_FX_CLOUDS1;
        } else if (k == B_LFO) {
            /* Press once = LFO 1/2 Basic; press again = LFO 2/2 Mod Matrix Routing! */
            ui.subpage = (ui.page == PAGE_LFO) ? (uint8_t)(ui.subpage ^ 1u) : 0u;
            ui.page = PAGE_LFO;
        } else if (k == B_SEQ) {
            ui.subpage = (ui.page == PAGE_SEQ) ? (uint8_t)(ui.subpage ^ 1u) : 0u;
            ui.page = PAGE_SEQ;
        } else if (k == B_GLO) {
            ui.page = PAGE_GLOBAL;
        } else if (k == B_SEL) {
            ui.track = (uint8_t)((ui.track + 1u) % NUM_SELECT_SLOTS);
            if (ui.track == 5u) { ui.page = PAGE_MIX; ui.subpage = 0u; }
            else if (ui.track == 4u) { ui.page = PAGE_FX_CLOUDS1; ui.subpage = 0u; }
            else if (ui.page != PAGE_SEQ && ui.page != PAGE_LFO) { ui.page = PAGE_RINGS; ui.subpage = 0u; }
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
                app_say("SAVED", "BASE SETUP");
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

    /* 7 Rotary Encoders:
     *   EN_SELECT = Track / 4-TRK MIX
     *   EN_ALGO   = 14 Musical Scales (always accessible!)
     *   EN_PRESET = Root Key (C..B, replaces factory presets!) */
    for (k = 0; k < NE; k++) {
        if ((e = plat_enc((int)k)) == 0) continue;
        ui.redraw = 1u;
        if (k == EN_SELECT) {
            ui.track = (uint8_t)(((int32_t)ui.track + e + (int32_t)NUM_SELECT_SLOTS) % (int32_t)NUM_SELECT_SLOTS);
            if (ui.track == 5u) { ui.page = PAGE_MIX; ui.subpage = 0u; }
            else if (ui.track == 4u) { ui.page = PAGE_FX_CLOUDS1; ui.subpage = 0u; }
            else if (ui.page != PAGE_SEQ && ui.page != PAGE_LFO) { ui.page = PAGE_RINGS; ui.subpage = 0u; }
            app_say("SELECT", TRACK_NAMES[ui.track]);
        } else if (k == EN_ALGO) {
            g_save.seq_scale = (uint8_t)(((int32_t)g_save.seq_scale + e + (int32_t)NUM_SCALES) % (int32_t)NUM_SCALES);
            g_dirty = 1u;
            app_say("SCALE", SCALES[g_save.seq_scale].name);
        } else if (k == EN_PRESET) {
            g_save.seq_root = (uint8_t)(((int32_t)g_save.seq_root + e + 12) % 12);
            g_dirty = 1u;
            app_say("ROOT", ROOT_NAMES[g_save.seq_root]);
        } else {
            edit_knob(k - EN_K1, e);
        }
    }

    if (keys != ui.keys || btn != ui.btn) ui.redraw = 1u;
    ui.keys = keys;
    ui.btn = btn;

    uint32_t b_led = 0u;
    if (ui.page == PAGE_MIX) b_led |= 1u << B_HOME;
    else if (ui.page == PAGE_RINGS) b_led |= 1u << B_EDIT;
    else if (ui.page == PAGE_VOICE) b_led |= 1u << B_ENV;
    else if (ui.page >= PAGE_FX_CLOUDS1 && ui.page <= PAGE_FX_MODE) b_led |= 1u << B_FX;
    else if (ui.page == PAGE_LFO) b_led |= 1u << B_LFO;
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
    plat_leds(b_led, k_led);
}

/* ----------------------------------------------------- 240x240 TFT UI --- */
static void draw_knob_card(int32_t x, int32_t y, const char *lbl, const char *val, float norm, uint16_t accent) {
    cv_rect(x, y, 56, 56, C_LINE);
    cv_rect(x + 1, y + 1, 54, 54, C_BLACK);
    cv_text(x + 4, y + 4, &FONT_XS, lbl, C_GRAY);
    cv_text(x + 4, y + 20, &FONT_XS, val, C_WHITE);
    int32_t bw = (int32_t)(aether_clampf(norm, 0.0f, 1.0f) * 48.0f);
    cv_rect(x + 4, y + 42, 48, 8, C_LINE);
    if (bw > 0) cv_rect(x + 4, y + 42, bw, 8, accent);
}

static void get_knob_info(uint32_t k_idx, const char **lbl, char *val, float *norm) {
    uint8_t t = ui.track < 4u ? ui.track : 1u;
    const AetherRingsParams *rp = (t >= 1u && t <= 3u) ? &g_eng.rings[t - 1u].params : &g_eng.rings[0].params;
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

    case PAGE_RINGS:
        if (ui.track == 0u) {
            if (k_idx == 0u) { *lbl = "DETUNE"; *norm = g_eng.drone.params.detune; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "HARM"; *norm = g_eng.drone.params.harmonics; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "CUTOFF"; *norm = g_eng.drone.params.cutoff; pct_text(*norm, val); }
            else { *lbl = "DRIFT"; *norm = g_eng.drone.params.drift; pct_text(*norm, val); }
        } else if (ui.subpage == 0u) {
            if (k_idx == 0u) { *lbl = "STRUCT"; *norm = rp->structure; pct_text(*norm, val); }
            else if (k_idx == 1u) { *lbl = "BRIGHT"; *norm = rp->brightness; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "DAMP"; *norm = rp->damping; pct_text(*norm, val); }
            else { *lbl = "POS"; *norm = rp->position; pct_text(*norm, val); }
        } else {
            if (k_idx == 0u) { *lbl = "MODEL"; *norm = (float)rp->model * 0.5f; text_cat(val, RINGS_MODEL_NAMES[rp->model % RINGS_MODEL_COUNT]); }
            else if (k_idx == 1u) { *lbl = "POLY"; *norm = (float)rp->polyphony * 0.25f; int_text(rp->polyphony, val); text_cat(val, " VCE"); }
            else if (k_idx == 2u) { *lbl = "EXCITE"; *norm = rp->exciter_tone; pct_text(*norm, val); }
            else { *lbl = "DETUNE"; *norm = rp->detune; pct_text(*norm, val); }
        }
        break;

    case PAGE_VOICE:
        if (ui.track == 0u) {
            if (k_idx == 0u) { *lbl = "DRONE"; *norm = (float)g_eng.drone.params.algo * 0.33f; text_cat(val, DRONE_ALGO_NAMES[g_eng.drone.params.algo]); }
            else if (k_idx == 1u) { *lbl = "CUTOFF"; *norm = g_eng.drone.params.cutoff; pct_text(*norm, val); }
            else if (k_idx == 2u) { *lbl = "WIDTH"; *norm = g_eng.drone.params.stereo_width; pct_text(*norm, val); }
            else { *lbl = "HOLD"; *norm = g_eng.drone.params.hold ? 1.0f : 0.0f; text_cat(val, g_eng.drone.params.hold ? "ON" : "KEY"); }
        } else {
            if (k_idx == 0u) { *lbl = "MODEL"; *norm = (float)rp->model * 0.5f; text_cat(val, RINGS_MODEL_NAMES[rp->model % RINGS_MODEL_COUNT]); }
            else if (k_idx == 1u) { *lbl = "POLY"; *norm = (float)rp->polyphony * 0.25f; int_text(rp->polyphony, val); text_cat(val, " VCE"); }
            else if (k_idx == 2u) { *lbl = "EXCITE"; *norm = rp->exciter_tone; pct_text(*norm, val); }
            else { *lbl = "DETUNE"; *norm = rp->detune; pct_text(*norm, val); }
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

    case PAGE_FX_MODE:
        if (k_idx == 0u) { *lbl = "CLD MD"; *norm = (float)g_eng.clouds.params.mode * 0.5f; text_cat(val, CLOUDS_MODE_NAMES[g_eng.clouds.params.mode]); }
        else if (k_idx == 1u) { *lbl = "CLD Q"; *norm = (float)g_eng.clouds.params.quality * 0.33f; text_cat(val, CLOUDS_QUAL_NAMES[g_eng.clouds.params.quality]); }
        else if (k_idx == 2u) { *lbl = "MORPH"; *norm = g_eng.master.filter_morph; text_cat(val, *norm < 0.33f ? "LP" : (*norm < 0.66f ? "BP" : "HP")); }
        else { *lbl = "DLY MX"; *norm = g_eng.master.delay_mix; pct_text(*norm, val); }
        break;

    case PAGE_LFO: {
        static const char *const SN[4] = { "LFO 1", "LFO 2", "LFO 3", "LFO 4" };
        const AetherLfoParams *lp = &g_eng.lfo[ui.lfo_slot & 3u];
        if (k_idx == 0u) {
            *lbl = "SLOT";
            *norm = (float)((ui.lfo_slot & 3u) + 1u) * 0.25f;
            text_cat(val, SN[ui.lfo_slot & 3u]);
        } else if (ui.subpage == 0u) {
            if (k_idx == 1u) {
                float hz = 0.04f * aether_exp2f(aether_clampf(lp->rate, 0.0f, 1.0f) * 7.64f);
                *lbl = "RATE";
                *norm = lp->rate;
                hz_text(hz, val);
            } else if (k_idx == 2u) {
                *lbl = "SHAPE";
                *norm = (float)(lp->shape % LFO_SHAPE_COUNT) * (1.0f / (float)(LFO_SHAPE_COUNT - 1u));
                text_cat(val, LFO_SHAPE_NAMES[lp->shape % LFO_SHAPE_COUNT]);
            } else {
                *lbl = "DEPTH";
                *norm = lp->depth;
                pct_text(*norm, val);
            }
        } else {
            if (k_idx == 1u) {
                *lbl = "TRK";
                *norm = (float)lp->target_track * 0.2f;
                text_cat(val, LFO_TRK_NAMES[lp->target_track % LFO_TRK_COUNT]);
            } else if (k_idx == 2u) {
                uint8_t cnt = lfo_param_count(lp->target_track);
                *lbl = "DEST";
                *norm = cnt > 1u ? (float)lp->target_param / (float)(cnt - 1u) : 0.0f;
                text_cat(val, lfo_param_name(lp->target_track, lp->target_param));
            } else {
                *lbl = "DEPTH";
                *norm = lp->depth;
                pct_text(*norm, val);
            }
        }
        break;
    }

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
        else { *lbl = "BASE"; *norm = 0.5f; text_cat(val, "INIT"); }
        break;
    default:
        break;
    }
}

static void draw_screen(void) {
    static const uint16_t TRK_COL[NUM_SELECT_SLOTS] = {
        RGB(90, 210, 240),  /* TR1 Drone: Cyan */
        RGB(250, 180, 70),  /* TR2 String: Amber */
        RGB(110, 230, 140), /* TR3 Membrane: Mint */
        RGB(210, 140, 250), /* TR4 Sympathetic: Lavender */
        RGB(255, 110, 110), /* Master FX: Coral */
        RGB(240, 240, 120)  /* 4-TRK MIX: Warm Yellow */
    };
    static const char *const PAGE_TITLE[PAGE_COUNT] = {
        "MIXER", "RINGS 1/2", "VOICE", "CLOUDS 1/4", "CLOUDS 2/4",
        "FILTER 3/4", "FX MOD 4/4", "LFO 1/2", "SEQ 1/2", "GLOBAL"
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

    /* Band 2 (32..96): Active Track, Model/Poly, Live Root+Scale, 4-Track Meters */
    cv_begin(240, 64, C_BLACK);
    cv_rect(6, 4, 98, 22, accent);
    cv_text(10, 9, &FONT_XS, TRACK_NAMES[ui.track], C_BLACK);

    const char *ptitle = PAGE_TITLE[ui.page];
    if (ui.page == PAGE_RINGS) ptitle = (ui.track == 0u) ? "DRONE" : (ui.subpage == 0u ? "RINGS 1/2" : "RINGS 2/2");
    else if (ui.page == PAGE_LFO) ptitle = (ui.subpage == 0u) ? "LFO 1/2" : "LFO MOD 2/2";
    else if (ui.page == PAGE_SEQ) ptitle = (ui.subpage == 0u) ? "SEQ 1/2" : "SEQ 2/2";
    cv_text(112, 6, &FONT_XS, ptitle, C_WHITE);

    if (ui.track == 0u) {
        cv_text(112, 20, &FONT_XS, DRONE_ALGO_NAMES[g_eng.drone.params.algo], C_GRAY);
    } else if (ui.track <= 3u) {
        const AetherRingsParams *rp = &g_eng.rings[ui.track - 1u].params;
        char sub[24] = "";
        text_cat(sub, RINGS_MODEL_NAMES[rp->model % RINGS_MODEL_COUNT]);
        text_cat(sub, " ");
        int_text(rp->polyphony, t);
        text_cat(sub, t);
        text_cat(sub, "V");
        if (rp->transpose != 0) {
            text_cat(sub, " ");
            signed_text(rp->transpose / 12, t);
            text_cat(sub, t);
            text_cat(sub, "O");
        }
        cv_text(112, 20, &FONT_XS, sub, C_GRAY);
    } else if (ui.track == 4u) {
        cv_text(112, 20, &FONT_XS, CLOUDS_MODE_NAMES[g_eng.clouds.params.mode], C_GRAY);
    } else {
        cv_text(112, 20, &FONT_XS, ui.subpage == 0u ? "ALL VOL" : (ui.subpage == 1u ? "CLD SEND" : "MUTE"), C_GRAY);
    }

    /* Live Key + Scale readout (controlled anytime by PRESET=Root, ALGO=Scale) */
    char ks[24] = "";
    text_cat(ks, ROOT_NAMES[g_save.seq_root % 12u]);
    text_cat(ks, " ");
    text_cat(ks, SCALES[g_save.seq_scale % NUM_SCALES].name);
    cv_text(6, 36, &FONT_XS, ks, C_AMB);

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

    /* Band 4 (160..212): Context Strip (LFO Matrix / SEQ Grid / GLO Diag / 27-Key Touch) */
    cv_begin(240, 52, C_BLACK);
    if (ui.page == PAGE_LFO) {
        static const char *const LN[4] = { "L1:", "L2:", "L3:", "L4:" };
        for (uint32_t i = 0u; i < AETHER_NUM_LFOS; ++i) {
            const AetherLfoParams *lp = &g_eng.lfo[i];
            int32_t ry = 2 + (int32_t)i * 12;
            char line[32] = "";
            text_cat(line, LN[i]);
            text_cat(line, LFO_TRK_SHORT[lp->target_track % LFO_TRK_COUNT]);
            if (lp->target_track != LFO_TRK_OFF) {
                text_cat(line, " ");
                text_cat(line, lfo_param_name(lp->target_track, lp->target_param));
            }
            uint16_t tc = (i == (uint32_t)(ui.lfo_slot & 3u)) ? C_WHITE : C_GRAY;
            cv_text(6, ry, &FONT_T, line, tc);

            /* Live bipolar LFO bar on the right */
            int32_t bx = 148, bw = 84;
            cv_rect(bx, ry + 2, bw, 8, C_LINE);
            int32_t mid = bx + bw / 2;
            int32_t dx = (int32_t)(g_eng.lfo_state[i].value * (float)(bw / 2 - 2));
            uint16_t bc = (lp->depth > 0.01f && lp->target_track != LFO_TRK_OFF) ? accent : C_DIM;
            if (dx >= 0) cv_rect(mid, ry + 3, dx > 1 ? dx : 2, 6, bc);
            else         cv_rect(mid + dx, ry + 3, -dx, 6, bc);
        }
    } else if (ui.page == PAGE_SEQ) {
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
    cv_text(6, 8, &FONT_XS, "ALGO:SCALE  PRE:ROOT  REC:FRZ", C_GRAY);
    cv_blit(0, 212);
}

void app_ui_init(void) {
    palette_set(g_save.theme);
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.track = 1u; /* Start focused on TR2 STRING */
    ui.page = PAGE_RINGS;
    ui.redraw = 1u;
}

void app_input_only(void) {
    handle_input();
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
    else if (!strcmp(what, "scale")) *got = (int)g_save.seq_scale;
    else if (!strcmp(what, "root"))  *got = (int)g_save.seq_root;
    else if (!strcmp(what, "freeze"))*got = (int)g_eng.clouds.params.freeze;
    else if (!strcmp(what, "play"))  *got = (int)g_seq_playing;
    else if (!strcmp(what, "dirty")) *got = (int)g_dirty;
    else if (!strcmp(what, "bpm"))   *got = (int)g_save.bpm;
    else if (!strcmp(what, "octave"))*got = (int)g_save.octave;
    else if (!strcmp(what, "two_cores")) *got = (int)g_two_cores;
    else if (!strcmp(what, "lfo0_trk"))  *got = (int)g_eng.lfo[0].target_track;
    else if (!strcmp(what, "lfo0_dst"))  *got = (int)g_eng.lfo[0].target_param;
    else if (!strcmp(what, "lfo2_trk"))  *got = (int)g_eng.lfo[2].target_track;
    else if (!strcmp(what, "lfo3_trk"))  *got = (int)g_eng.lfo[3].target_track;
    else if (!strcmp(what, "tr4_trans")) *got = (int)g_eng.rings[2].params.transpose;
    else return 0;
    return 1;
}
#endif
