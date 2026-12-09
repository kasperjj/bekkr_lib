/*
 * bk_saturate — see include/bekkr/saturate.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 1..50 drive knob: gain = 1 + k/50·9
 * (1.18× .. 10×), here expressed in dB; the default 10 → 2.8× → 8.94 dB.
 * The range is widened down to 0 dB (unity), which the knob could not
 * reach.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/saturate.h"

static const bk_param_info k_params[BK_SATURATE_NUM_PARAMS] = {
    { "drive", "Drive", "dB",
      "How hard the signal is pushed into the curve. More drive means more "
      "harmonics and squashed peaks; quiet passages keep their level.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 20.0f, 8.9432f, 0, NULL },
    { "warmth", "Warmth", "",
      "Harmonic balance: 0 is symmetric odd-order fuzz, 1 leans into "
      "rounder, tube-like even harmonics.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

static void update_derived(bk_saturate *s, int param) {
    const int all = param < 0;
    if (all || param == BK_SATURATE_DRIVE)
        s->drive = pow(10.0, (double)s->params[BK_SATURATE_DRIVE] / 20.0);
    if (all || param == BK_SATURATE_WARMTH) {
        s->bias = 0.35 * (double)s->params[BK_SATURATE_WARMTH];
        s->tb = tanh(s->bias);
    }
    /* Small-signal unity: slope of tanh(drive·x + bias) at x = 0. */
    s->den = s->drive * (1.0 - s->tb * s->tb);
}

bk_status bk_saturate_init(bk_saturate *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_SATURATE_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    return BK_OK;
}

void bk_saturate_reset(bk_saturate *s) {
    (void)s;  /* stateless */
}

void bk_saturate_set_param(bk_saturate *s, int param, float value) {
    if (param < 0 || param >= BK_SATURATE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_saturate_get_param(const bk_saturate *s, int param) {
    if (param < 0 || param >= BK_SATURATE_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

float bk_saturate_tick(bk_saturate *s, float input) {
    /* Asymmetry comes from a bias offset rather than switching curves
     * per half-wave, so there is no derivative kink at zero to buzz on
     * quiet material. */
    double driven = s->drive * (double)input;
    return (float)((tanh(driven + s->bias) - s->tb) / s->den);
}

void bk_saturate_process(bk_saturate *s, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_saturate_tick(s, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_saturate_init((bk_saturate *)u, sr);
}
static void  g_reset(void *u) { bk_saturate_reset((bk_saturate *)u); }
static void  g_set(void *u, int p, float v) { bk_saturate_set_param((bk_saturate *)u, p, v); }
static float g_get(const void *u, int p) { return bk_saturate_get_param((const bk_saturate *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_saturate_process((bk_saturate *)u, in[0], out[0], n);
}

const bk_unit_class bk_saturate_class = {
    .id = "saturate",
    .name = "Saturator",
    .category = "distortion",
    .description = "Gentle harmonic warmth that thickens without getting louder. Warmth "
        "shifts from odd-order fuzz toward rounder even-order tube-style harmonics. "
        "Good on pads and bass.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_SATURATE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_saturate),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
