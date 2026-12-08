/*
 * bk_tilt_eq — see include/bekkr/tilt_eq.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls:
 *   tilt  = (p − 50)/50 · 12 dB (low shelf −tilt/2, high shelf +tilt/2)
 *   pivot = 200 · 20^(p/100) Hz (default 50 → 894.43 Hz)
 *   mix   = p/100
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/tilt_eq.h"

static const bk_param_info k_params[BK_TILT_EQ_NUM_PARAMS] = {
    { "tilt", "Tilt", "dB",
      "Positive brightens (highs up, lows down), negative darkens. The "
      "value is the total difference between the two shelves.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "pivot", "Pivot", "Hz",
      "Crossover frequency that stays unchanged as you tilt.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 200.0f, 4000.0f, 894.427f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is fully tilted.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_tilt_eq *t) {
    double tilt = t->params[BK_TILT_EQ_TILT];
    double pivot = t->params[BK_TILT_EQ_PIVOT];
    dsp_biquad_make(t->coef[0], DSP_BQ_LOW_SHELF, pivot, 0.7, -tilt / 2.0, t->sample_rate);
    dsp_biquad_make(t->coef[1], DSP_BQ_HIGH_SHELF, pivot, 0.7, tilt / 2.0, t->sample_rate);
}

bk_status bk_tilt_eq_init(bk_tilt_eq *t, float sample_rate) {
    if (!t || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(t, 0, sizeof(*t));
    t->sample_rate = sample_rate;
    for (int i = 0; i < BK_TILT_EQ_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    update_derived(t);
    return BK_OK;
}

void bk_tilt_eq_reset(bk_tilt_eq *t) {
    memset(t->state, 0, sizeof(t->state));
}

void bk_tilt_eq_set_param(bk_tilt_eq *t, int param, float value) {
    if (param < 0 || param >= BK_TILT_EQ_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == t->params[param]) return;
    t->params[param] = v;
    update_derived(t);
}

float bk_tilt_eq_get_param(const bk_tilt_eq *t, int param) {
    if (param < 0 || param >= BK_TILT_EQ_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

void bk_tilt_eq_tick(bk_tilt_eq *t, float *l, float *r) {
    const double mix = t->params[BK_TILT_EQ_MIX];
    float *io[2] = { l, r };
    for (int ch = 0; ch < 2; ch++) {
        double dry = (double)*io[ch];
        double x = dsp_biquad_tick(t->coef[0], t->state[ch][0], dry);
        x = dsp_biquad_tick(t->coef[1], t->state[ch][1], x);
        *io[ch] = (float)((1.0 - mix) * dry + mix * x);
    }
}

void bk_tilt_eq_process(bk_tilt_eq *t, const float *in_l, const float *in_r,
                        float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_tilt_eq_tick(t, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_tilt_eq_init((bk_tilt_eq *)u, sr);
}
static void  g_reset(void *u) { bk_tilt_eq_reset((bk_tilt_eq *)u); }
static void  g_set(void *u, int p, float v) { bk_tilt_eq_set_param((bk_tilt_eq *)u, p, v); }
static float g_get(const void *u, int p) { return bk_tilt_eq_get_param((const bk_tilt_eq *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_tilt_eq_process((bk_tilt_eq *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_tilt_eq_class = {
    .id = "tilt_eq",
    .name = "Tilt EQ",
    .category = "eq",
    .description = "One-knob tonal balance: tilts the spectrum brighter or darker around "
        "a pivot frequency. The fast mastering move for overall brightness.",
    .references = "R. Bristow-Johnson, \"Cookbook formulae for audio EQ biquad filter "
        "coefficients\".",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_TILT_EQ_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_tilt_eq),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
