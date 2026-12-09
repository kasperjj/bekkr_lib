/*
 * bk_fm_voice — see include/bekkr/fm_voice.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: index i → 7.5 · i / 100
 * rad; decay d → 0.05 + 2.95 · (d/100)² s; mod-decay m → 0.02 + 0.98 ·
 * (m/100)² s (both one-pole time constants); ratio is the same index
 * into the ratio table. MIDI velocity v → v / 127.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/fm_voice.h"

static const double k_ratios[] = {
    0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5, 4.0, 5.0, 6.0, 7.0, 8.0
};
static const char *const k_ratio_labels[] = {
    "0.5", "1", "1.5", "2", "2.5", "3", "3.5", "4", "5", "6", "7", "8"
};

static const bk_param_info k_params[BK_FM_VOICE_NUM_PARAMS] = {
    { "ratio", "Ratio", "",
      "Modulator frequency as a multiple of the note. Whole numbers give "
      "harmonic, in-tune tones; halves (1.5, 2.5, 3.5) give bells and clang.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 11.0f, 3.0f, 12, k_ratio_labels },
    { "index", "Index", "rad",
      "Modulation depth at the attack. Higher is brighter and harsher, with "
      "more sidebands.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 7.5f, 3.0f, 0, NULL },
    { "decay", "Decay", "s",
      "Amp envelope time constant: how long the note rings.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.05f, 3.0f, 0.7875f, 0, NULL },
    { "mod_decay", "Mod Decay", "s",
      "Modulator envelope time constant: how fast the brightness fades. "
      "Shorter than decay gives the bright-attack, mellow-tail tine.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.02f, 1.0f, 0.1082f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones (carrier and modulator together).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_fm_voice *v, int param) {
    const int all = param < 0;
    double sr = v->sample_rate;
    v->ratio = k_ratios[(int)v->params[BK_FM_VOICE_RATIO]];
    if (all || param == BK_FM_VOICE_BEND)
        v->bend_mult = voice_semitones(v->params[BK_FM_VOICE_BEND]);
    if (all || param == BK_FM_VOICE_DECAY)
        v->amp_coef = bk_onepole_tau(v->params[BK_FM_VOICE_DECAY], sr);
    if (all || param == BK_FM_VOICE_MOD_DECAY)
        v->mod_coef = bk_onepole_tau(v->params[BK_FM_VOICE_MOD_DECAY], sr);
}

bk_status bk_fm_voice_init(bk_fm_voice *v, float sample_rate) {
    if (!v || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(v, 0, sizeof(*v));
    v->sample_rate = sample_rate;
    for (int i = 0; i < BK_FM_VOICE_NUM_PARAMS; i++) v->params[i] = k_params[i].def;
    update_derived(v, -1);
    bk_fm_voice_reset(v);
    return BK_OK;
}

void bk_fm_voice_reset(bk_fm_voice *v) {
    v->freq = 440.0;
    v->carrier_phase = 0.0;
    v->mod_phase = 0.0;
    v->amp_env = 0.0;
    v->mod_env = 0.0;
}

void bk_fm_voice_set_param(bk_fm_voice *v, int param, float value) {
    if (param < 0 || param >= BK_FM_VOICE_NUM_PARAMS) return;
    float x = bk_param_sanitize(&k_params[param], value);
    if (x == v->params[param]) return;
    v->params[param] = x;
    update_derived(v, param);
}

float bk_fm_voice_get_param(const bk_fm_voice *v, int param) {
    if (param < 0 || param >= BK_FM_VOICE_NUM_PARAMS) return 0.0f;
    return v->params[param];
}

void bk_fm_voice_note_on(bk_fm_voice *v, float frequency, float velocity) {
    if (!(frequency > 0.0f)) return;
    if (!(velocity >= 0.0f)) velocity = 0.0f;
    if (velocity > 1.0f) velocity = 1.0f;
    v->freq = frequency;
    v->carrier_phase = 0.0;
    v->mod_phase = 0.0;
    v->amp_env = velocity;
    v->mod_env = 1.0;
}

float bk_fm_voice_tick(bk_fm_voice *v) {
    if (v->amp_env < 0.0001) return 0.0f;

    double index = v->params[BK_FM_VOICE_INDEX];
    double freq = v->freq * v->bend_mult;
    double carrier_dt = freq / v->sample_rate;
    double mod_dt = freq * v->ratio / v->sample_rate;

    double mod = sin(BK_TWO_PI * v->mod_phase) * index * v->mod_env;
    double out = sin(BK_TWO_PI * v->carrier_phase + mod) * v->amp_env;

    v->carrier_phase += carrier_dt;
    if (v->carrier_phase >= 1.0) v->carrier_phase -= floor(v->carrier_phase);
    v->mod_phase += mod_dt;
    if (v->mod_phase >= 1.0) v->mod_phase -= floor(v->mod_phase);

    v->amp_env -= v->amp_coef * v->amp_env;
    v->mod_env -= v->mod_coef * v->mod_env;
    return (float)out;
}

void bk_fm_voice_process(bk_fm_voice *v, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_fm_voice_tick(v);
}

int bk_fm_voice_active(const bk_fm_voice *v) {
    return v->amp_env >= 0.0001;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_fm_voice_init((bk_fm_voice *)u, sr);
}
static void  g_reset(void *u) { bk_fm_voice_reset((bk_fm_voice *)u); }
static void  g_set(void *u, int p, float v) { bk_fm_voice_set_param((bk_fm_voice *)u, p, v); }
static float g_get(const void *u, int p) { return bk_fm_voice_get_param((const bk_fm_voice *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_fm_voice_process((bk_fm_voice *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_fm_voice_note_on((bk_fm_voice *)u, hz, vel); }

static int   g_active(const void *u) { return bk_fm_voice_active((const bk_fm_voice *)u); }

const bk_unit_class bk_fm_voice_class = {
    .id = "fm_voice",
    .name = "FM Voice",
    .category = "voice",
    .description = "Two-operator FM voice with separate amp and modulator decays: "
        "electric pianos, tines, bells and clangy plucks. Each note starts bright "
        "and mellows as it rings.",
    .references = "J. Chowning, \"The synthesis of complex audio spectra by means of "
        "frequency modulation\", J. Audio Eng. Soc. 21(7), 1973.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_FM_VOICE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_fm_voice),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
};
