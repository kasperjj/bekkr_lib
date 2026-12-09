/*
 * bk_gain — see include/bekkr/gain.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/gain.h"

static const bk_param_info k_params[BK_GAIN_NUM_PARAMS] = {
    { "gain", "Gain", "",
      "Linear multiplier: 0 silences, 1 passes the signal unchanged, 2 doubles "
      "it. Applied exactly, so it follows audio-rate modulation.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
};

bk_status bk_gain_init(bk_gain *g, float sample_rate) {
    if (!g || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    for (int i = 0; i < BK_GAIN_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    return BK_OK;
}

void bk_gain_reset(bk_gain *g) { (void)g; }

void bk_gain_set_param(bk_gain *g, int param, float value) {
    if (param < 0 || param >= BK_GAIN_NUM_PARAMS) return;
    g->params[param] = bk_param_sanitize(&k_params[param], value);
}

float bk_gain_get_param(const bk_gain *g, int param) {
    if (param < 0 || param >= BK_GAIN_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

float bk_gain_tick(bk_gain *g, float in) {
    return in * g->params[BK_GAIN_GAIN];
}

void bk_gain_process(bk_gain *g, const float *in, float *out, int frames) {
    float k = g->params[BK_GAIN_GAIN];
    for (int i = 0; i < frames; i++) out[i] = in[i] * k;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_gain_init((bk_gain *)u, sr);
}
static void  g_reset(void *u) { bk_gain_reset((bk_gain *)u); }
static void  g_set(void *u, int p, float v) { bk_gain_set_param((bk_gain *)u, p, v); }
static float g_get(const void *u, int p) { return bk_gain_get_param((const bk_gain *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_gain_process((bk_gain *)u, in[0], out[0], n);
}

const bk_unit_class bk_gain_class = {
    .id = "gain",
    .name = "Gain",
    .category = "utility",
    .description = "Exact linear gain (0 .. 2), no curve or smoothing: a mixing level or "
        "an amplitude to modulate sample by sample. For an analog-style squared, slewed "
        "amplifier use vca; for master level in dB use trim.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_GAIN_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_gain),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
