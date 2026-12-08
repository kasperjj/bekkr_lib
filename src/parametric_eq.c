/*
 * bk_parametric_eq, bk_parametric_eq_stereo — see
 * include/bekkr/parametric_eq.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (50 = flat):
 *   low/mid/high  = (p − 50)/50 · 12 dB
 *   mid_frequency = 200 · 20^(p/100) Hz (default 50 → 894.43 Hz)
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/parametric_eq.h"

static const bk_param_info k_params[BK_PARAMETRIC_EQ_NUM_PARAMS] = {
    { "low", "Low", "dB",
      "Low shelf at 100 Hz: add weight and thump, or clear out rumble.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "mid", "Mid", "dB",
      "Broad bell at the mid frequency: cut mud or boxiness, lift presence.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "high", "High", "dB",
      "High shelf at 8 kHz: air and sparkle, or tame harshness.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "mid_frequency", "Mid Frequency", "Hz",
      "Centre of the mid bell, from low-mid mud (~300 Hz) to presence (~2 kHz).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 200.0f, 4000.0f, 894.427f, 0, NULL },
};

static void make_coefs(double coef[3][5], const float *params, double sr) {
    dsp_eq3_make(coef, params[BK_PARAMETRIC_EQ_LOW], params[BK_PARAMETRIC_EQ_MID],
                params[BK_PARAMETRIC_EQ_HIGH], params[BK_PARAMETRIC_EQ_MID_FREQUENCY], sr);
}

/* Redesign only the band `param` belongs to (same math as dsp_eq3_make). */
static void make_band(double coef[3][5], const float *params, double sr, int param) {
    switch (param) {
    case BK_PARAMETRIC_EQ_LOW:
        dsp_biquad_make(coef[0], DSP_BQ_LOW_SHELF, 100.0, 0.7, params[BK_PARAMETRIC_EQ_LOW], sr);
        break;
    case BK_PARAMETRIC_EQ_MID:
    case BK_PARAMETRIC_EQ_MID_FREQUENCY:
        dsp_biquad_make(coef[1], DSP_BQ_PEAK, params[BK_PARAMETRIC_EQ_MID_FREQUENCY], 0.7,
                        params[BK_PARAMETRIC_EQ_MID], sr);
        break;
    case BK_PARAMETRIC_EQ_HIGH:
        dsp_biquad_make(coef[2], DSP_BQ_HIGH_SHELF, 8000.0, 0.7, params[BK_PARAMETRIC_EQ_HIGH], sr);
        break;
    default:
        make_coefs(coef, params, sr);
        break;
    }
}

/* ── Mono ─────────────────────────────────────────────────────────── */

bk_status bk_parametric_eq_init(bk_parametric_eq *e, float sample_rate) {
    if (!e || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(e, 0, sizeof(*e));
    e->sample_rate = sample_rate;
    for (int i = 0; i < BK_PARAMETRIC_EQ_NUM_PARAMS; i++) e->params[i] = k_params[i].def;
    make_coefs(e->coef, e->params, e->sample_rate);
    return BK_OK;
}

void bk_parametric_eq_reset(bk_parametric_eq *e) {
    memset(e->state, 0, sizeof(e->state));
}

void bk_parametric_eq_set_param(bk_parametric_eq *e, int param, float value) {
    if (param < 0 || param >= BK_PARAMETRIC_EQ_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == e->params[param]) return;
    e->params[param] = v;
    make_band(e->coef, e->params, e->sample_rate, param);
}

float bk_parametric_eq_get_param(const bk_parametric_eq *e, int param) {
    if (param < 0 || param >= BK_PARAMETRIC_EQ_NUM_PARAMS) return 0.0f;
    return e->params[param];
}

float bk_parametric_eq_tick(bk_parametric_eq *e, float in) {
    return (float)dsp_eq3_tick((const double (*)[5])e->coef, e->state, (double)in);
}

void bk_parametric_eq_process(bk_parametric_eq *e, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_parametric_eq_tick(e, in[i]);
}

/* ── Stereo ───────────────────────────────────────────────────────── */

bk_status bk_parametric_eq_stereo_init(bk_parametric_eq_stereo *e, float sample_rate) {
    if (!e || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(e, 0, sizeof(*e));
    e->sample_rate = sample_rate;
    for (int i = 0; i < BK_PARAMETRIC_EQ_NUM_PARAMS; i++) e->params[i] = k_params[i].def;
    make_coefs(e->coef, e->params, e->sample_rate);
    return BK_OK;
}

void bk_parametric_eq_stereo_reset(bk_parametric_eq_stereo *e) {
    memset(e->state, 0, sizeof(e->state));
}

void bk_parametric_eq_stereo_set_param(bk_parametric_eq_stereo *e, int param, float value) {
    if (param < 0 || param >= BK_PARAMETRIC_EQ_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == e->params[param]) return;
    e->params[param] = v;
    make_band(e->coef, e->params, e->sample_rate, param);
}

float bk_parametric_eq_stereo_get_param(const bk_parametric_eq_stereo *e, int param) {
    if (param < 0 || param >= BK_PARAMETRIC_EQ_NUM_PARAMS) return 0.0f;
    return e->params[param];
}

void bk_parametric_eq_stereo_tick(bk_parametric_eq_stereo *e, float *l, float *r) {
    const double (*c)[5] = (const double (*)[5])e->coef;
    *l = (float)dsp_eq3_tick(c, e->state[0], (double)*l);
    *r = (float)dsp_eq3_tick(c, e->state[1], (double)*r);
}

void bk_parametric_eq_stereo_process(bk_parametric_eq_stereo *e,
                                     const float *in_l, const float *in_r,
                                     float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_parametric_eq_stereo_tick(e, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status gm_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_parametric_eq_init((bk_parametric_eq *)u, sr);
}
static void  gm_reset(void *u) { bk_parametric_eq_reset((bk_parametric_eq *)u); }
static void  gm_set(void *u, int p, float v) { bk_parametric_eq_set_param((bk_parametric_eq *)u, p, v); }
static float gm_get(const void *u, int p) {
    return bk_parametric_eq_get_param((const bk_parametric_eq *)u, p);
}
static void  gm_process(void *u, const float *const *in, float *const *out, int n) {
    bk_parametric_eq_process((bk_parametric_eq *)u, in[0], out[0], n);
}

static bk_status gs_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_parametric_eq_stereo_init((bk_parametric_eq_stereo *)u, sr);
}
static void  gs_reset(void *u) { bk_parametric_eq_stereo_reset((bk_parametric_eq_stereo *)u); }
static void  gs_set(void *u, int p, float v) {
    bk_parametric_eq_stereo_set_param((bk_parametric_eq_stereo *)u, p, v);
}
static float gs_get(const void *u, int p) {
    return bk_parametric_eq_stereo_get_param((const bk_parametric_eq_stereo *)u, p);
}
static void  gs_process(void *u, const float *const *in, float *const *out, int n) {
    bk_parametric_eq_stereo_process((bk_parametric_eq_stereo *)u, in[0], in[1], out[0], out[1], n);
}

#define EQ_REFERENCES "R. Bristow-Johnson, \"Cookbook formulae for audio EQ biquad " \
    "filter coefficients\"."

const bk_unit_class bk_parametric_eq_class = {
    .id = "parametric_eq",
    .name = "Parametric EQ",
    .category = "eq",
    .description = "Three-band EQ: low shelf at 100 Hz, sweepable mid bell, high shelf "
        "at 8 kHz, each ±12 dB. Broad, musical strokes for per-track tone.",
    .references = EQ_REFERENCES,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_PARAMETRIC_EQ_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_parametric_eq),
    .memory_size = NULL,
    .init = gm_init,
    .reset = gm_reset,
    .set_param = gm_set,
    .get_param = gm_get,
    .process = gm_process,
};

const bk_unit_class bk_parametric_eq_stereo_class = {
    .id = "parametric_eq_stereo",
    .name = "Parametric EQ (Stereo)",
    .category = "eq",
    .description = "Stereo three-band EQ for the mix bus: low shelf at 100 Hz, sweepable "
        "mid bell, high shelf at 8 kHz, each ±12 dB.",
    .references = EQ_REFERENCES,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_PARAMETRIC_EQ_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_parametric_eq_stereo),
    .memory_size = NULL,
    .init = gs_init,
    .reset = gs_reset,
    .set_param = gs_set,
    .get_param = gs_get,
    .process = gs_process,
};
