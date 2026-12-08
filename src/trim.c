/*
 * bk_trim — see include/bekkr/trim.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls: gain (p − 50)·0.24 dB
 * [50 → 0 dB]; pan p/50 − 1 → balance [50 → 0].
 */
#include <string.h>

#include "internal.h"
#include "bekkr/trim.h"

static const bk_param_info k_params[BK_TRIM_NUM_PARAMS] = {
    { "gain", "Gain", "dB",
      "Output level. Push it up to drive a following limiter harder, pull "
      "it down to tame the output.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "balance", "Balance", "",
      "Stereo balance: 0 passes both sides at unity, negative turns the "
      "right side down, positive the left.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_trim *t, int param) {
    if (param < 0 || param == BK_TRIM_GAIN)
        t->gain = pow(10.0, (double)t->params[BK_TRIM_GAIN] / 20.0);
    double g = t->gain;
    double pn = ((double)t->params[BK_TRIM_BALANCE] + 1.0) * 0.5;
    t->gain_l = g * ((pn <= 0.5) ? 1.0 : 2.0 * (1.0 - pn));
    t->gain_r = g * ((pn >= 0.5) ? 1.0 : 2.0 * pn);
}

bk_status bk_trim_init(bk_trim *t, float sample_rate) {
    if (!t || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(t, 0, sizeof(*t));
    t->sample_rate = sample_rate;
    for (int i = 0; i < BK_TRIM_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    update_derived(t, -1);
    return BK_OK;
}

void bk_trim_reset(bk_trim *t) { (void)t; }

void bk_trim_set_param(bk_trim *t, int param, float value) {
    if (param < 0 || param >= BK_TRIM_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == t->params[param]) return;
    t->params[param] = v;
    update_derived(t, param);
}

float bk_trim_get_param(const bk_trim *t, int param) {
    if (param < 0 || param >= BK_TRIM_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

void bk_trim_tick(bk_trim *t, float *l, float *r) {
    *l = (float)((double)*l * t->gain_l);
    *r = (float)((double)*r * t->gain_r);
}

void bk_trim_process(bk_trim *t, const float *in_l, const float *in_r,
                     float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        out_l[i] = (float)((double)in_l[i] * t->gain_l);
        out_r[i] = (float)((double)in_r[i] * t->gain_r);
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_trim_init((bk_trim *)u, sr);
}
static void  g_reset(void *u) { bk_trim_reset((bk_trim *)u); }
static void  g_set(void *u, int p, float v) { bk_trim_set_param((bk_trim *)u, p, v); }
static float g_get(const void *u, int p) { return bk_trim_get_param((const bk_trim *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_trim_process((bk_trim *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_trim_class = {
    .id = "trim",
    .name = "Trim",
    .category = "utility",
    .description = "Clean stereo gain (±12 dB) and linear balance, for setting the level "
        "into a limiter or taming the output.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_TRIM_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_trim),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
