/*
 * bk_kick — see include/bekkr/kick.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mapping from the original 0..100 controls (n = control / 100):
 *   tune         30 · 5^n Hz
 *   decay        0.008 + 1.992 · n² s
 *   pitch_sweep  36 · n st (the original's 0..3 octaves)
 *   shape        n
 */
#include <string.h>

#include "drum_common.h"
#include "bekkr/kick.h"

static const bk_param_info k_params[BK_KICK_NUM_PARAMS] = {
    { "tune", "Tune", "Hz",
      "Resting pitch the sweep falls to. Around 40-50 Hz for a deep sub "
      "kick, 80-150 Hz for a tighter, punchier one.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 30.0f, 150.0f, 67.08204f, 0, NULL },
    { "decay", "Decay", "s",
      "Amp envelope time constant: 0.008 is a snappy click, 0.5 a "
      "rounded thump, 2 a long booming tail.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.008f, 2.0f, 0.506f, 0, NULL },
    { "pitch_sweep", "Pitch Sweep", "st",
      "How far above the tune the pitch starts before dropping (in about "
      "30 ms). This is the 'thump': 0 is a plain sine, 24-36 a hard "
      "laser-like punch.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 36.0f, 21.6f, 0, NULL },
    { "shape", "Shape", "",
      "Drive into a soft clipper, from a pure sine (0) to a near square "
      "(1): adds harmonics so the kick cuts through on small speakers.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

static void update_derived(bk_kick *k, int param) {
    const int all = param < 0;
    if (all || param == BK_KICK_DECAY)
        k->amp_coef = bk_onepole_tau(k->params[BK_KICK_DECAY], k->sample_rate);
    if (all) k->pitch_coef = bk_onepole_tau(0.030, k->sample_rate);
}

bk_status bk_kick_init(bk_kick *k, float sample_rate) {
    if (!k || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(k, 0, sizeof(*k));
    k->sample_rate = sample_rate;
    for (int i = 0; i < BK_KICK_NUM_PARAMS; i++) k->params[i] = k_params[i].def;
    update_derived(k, -1);
    bk_kick_reset(k);
    return BK_OK;
}

void bk_kick_reset(bk_kick *k) {
    k->phase = 0.0;
    k->amp = 0.0;
    k->pitch_env = 0.0;
}

void bk_kick_set_param(bk_kick *k, int param, float value) {
    if (param < 0 || param >= BK_KICK_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == k->params[param]) return;
    k->params[param] = v;
    update_derived(k, param);
}

float bk_kick_get_param(const bk_kick *k, int param) {
    if (param < 0 || param >= BK_KICK_NUM_PARAMS) return 0.0f;
    return k->params[param];
}

void bk_kick_trigger(bk_kick *k, float velocity) {
    k->phase = 0.0;
    k->pitch_env = 1.0;
    k->amp = bk_drum_velocity(velocity);
}

float bk_kick_tick(bk_kick *k) {
    if (k->amp < BK_DRUM_SILENT) return 0.0f;

    double sweep_oct = (double)k->params[BK_KICK_PITCH_SWEEP] / 12.0;
    double freq = (double)k->params[BK_KICK_TUNE] * pow(2.0, k->pitch_env * sweep_oct);
    double dt = freq / k->sample_rate;

    double s = bk_drum_shaped_sine(k->phase, k->params[BK_KICK_SHAPE]);
    double out = s * k->amp;

    k->phase += dt;
    if (k->phase >= 1.0) k->phase -= 1.0;

    k->amp -= k->amp_coef * k->amp;
    k->pitch_env -= k->pitch_coef * k->pitch_env;
    return (float)out;
}

void bk_kick_process(bk_kick *k, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_kick_tick(k);
}

int bk_kick_active(const bk_kick *k) {
    return k->amp >= BK_DRUM_SILENT;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_kick_init((bk_kick *)u, sr);
}
static void  g_reset(void *u) { bk_kick_reset((bk_kick *)u); }
static void  g_set(void *u, int p, float v) { bk_kick_set_param((bk_kick *)u, p, v); }
static float g_get(const void *u, int p) { return bk_kick_get_param((const bk_kick *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_kick_process((bk_kick *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_kick_trigger((bk_kick *)u, vel);
}

static int   g_active(const void *u) { return bk_kick_active((const bk_kick *)u); }

const bk_unit_class bk_kick_class = {
    .id = "kick",
    .name = "Kick Drum",
    .category = "drum",
    .description = "Classic analog drum machine kick: a sine with a fast downward "
        "pitch sweep and exponential decay, from tight punch to long boom, with "
        "drive toward a square for extra bite.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_KICK_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_kick),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
};
