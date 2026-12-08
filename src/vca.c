/*
 * bk_vca — see include/bekkr/vca.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping: the original `gain` 0..100 (the usual modulation
 * target) is now 0..1; `drive` 10..50 (×1..×5) is now 0..13.98 dB.
 * The original only let the bleed through while its transport was
 * running; here it is always on (it multiplies the input, so silence
 * in still gives silence out). The applied gain starts closed after
 * init/reset and opens within about a millisecond.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/vca.h"

#define OPEN_S  0.0005
#define CLOSE_S 0.005
#define BLEED   0.001

static const bk_param_info k_params[BK_VCA_NUM_PARAMS] = {
    { "gain", "Gain", "",
      "Level, applied squared for a natural fade. Modulate it from an "
      "envelope for notes or an LFO for tremolo.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "drive", "Drive", "dB",
      "Pushes the output into soft tanh saturation for warmth; peak level "
      "stays about the same.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 13.9794f, 0.0f, 0, NULL },
};

static void update_derived(bk_vca *v, int param) {
    double g = v->params[BK_VCA_GAIN];
    v->target = g * g;
    if (param < 0 || param == BK_VCA_DRIVE)
        v->drive = pow(10.0, (double)v->params[BK_VCA_DRIVE] / 20.0);
}

bk_status bk_vca_init(bk_vca *v, float sample_rate) {
    if (!v || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(v, 0, sizeof(*v));
    v->sample_rate = sample_rate;
    v->open_coef = bk_onepole_tau(OPEN_S, sample_rate);
    v->close_coef = bk_onepole_tau(CLOSE_S, sample_rate);
    for (int i = 0; i < BK_VCA_NUM_PARAMS; i++) v->params[i] = k_params[i].def;
    update_derived(v, -1);
    return BK_OK;
}

void bk_vca_reset(bk_vca *v) { v->current = 0.0; }

void bk_vca_set_param(bk_vca *v, int param, float value) {
    if (param < 0 || param >= BK_VCA_NUM_PARAMS) return;
    float x = bk_param_sanitize(&k_params[param], value);
    if (x == v->params[param]) return;
    v->params[param] = x;
    update_derived(v, param);
}

float bk_vca_get_param(const bk_vca *v, int param) {
    if (param < 0 || param >= BK_VCA_NUM_PARAMS) return 0.0f;
    return v->params[param];
}

float bk_vca_tick(bk_vca *v, float input) {
    double coef = (v->target > v->current) ? v->open_coef : v->close_coef;
    v->current += (v->target - v->current) * coef;

    double gain = v->current + BLEED * (1.0 - v->current);
    double out = input * gain;
    /* Values just above 1 (from float dB) still saturate, like any drive
     * setting above the original's minimum. */
    if (v->drive > 1.0) out = tanh(out * v->drive) / v->drive;
    return (float)out;
}

void bk_vca_process(bk_vca *v, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_vca_tick(v, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_vca_init((bk_vca *)u, sr);
}
static void  g_reset(void *u) { bk_vca_reset((bk_vca *)u); }
static void  g_set(void *u, int p, float v) { bk_vca_set_param((bk_vca *)u, p, v); }
static float g_get(const void *u, int p) { return bk_vca_get_param((const bk_vca *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_vca_process((bk_vca *)u, in[0], out[0], n);
}

const bk_unit_class bk_vca_class = {
    .id = "vca",
    .name = "VCA",
    .category = "dynamics",
    .description = "Analog-style amplifier to modulate: squared gain response, fast open "
        "and slower close, a whisper of bleed, and optional tanh drive. The standard "
        "envelope or tremolo target.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_VCA_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_vca),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
