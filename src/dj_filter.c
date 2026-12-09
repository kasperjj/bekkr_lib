/*
 * bk_dj_filter — see include/bekkr/dj_filter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original integer controls:
 *   filter    = p/100 (original −100..100; −2..2 was the bypass deadzone,
 *               here |filter| < 0.025)
 *   resonance = p/100, Q = 0.7 + 7.3 · resonance
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/dj_filter.h"

#define DEADZONE 0.025

static const bk_param_info k_params[BK_DJ_FILTER_NUM_PARAMS] = {
    { "filter", "Filter", "",
      "Negative: lowpass, closing from 20 kHz down to 50 Hz as you turn "
      "further. Positive: highpass, rising from 50 Hz to 20 kHz. Centre "
      "is bypass.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
    { "resonance", "Resonance", "",
      "Emphasis at the cutoff: a sharper, more obvious sweep.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_dj_filter *f) {
    double filt = f->params[BK_DJ_FILTER_FILTER];
    f->bypass = (filt > -DEADZONE && filt < DEADZONE);
    double q = f->bypass ? 0.7 : 0.7 + (double)f->params[BK_DJ_FILTER_RESONANCE] * 7.3;
    double t = fabs(filt);
    double cutoff;
    f->lowpass = filt < 0.0;
    if (f->bypass) {
        cutoff = 20000.0;
        f->lowpass = 1;
    } else if (f->lowpass) {
        cutoff = 20000.0 * pow(50.0 / 20000.0, t);
    } else {
        cutoff = 50.0 * pow(20000.0 / 50.0, t);
    }
    dsp_svf_make(f->coef, dsp_svf_g(cutoff, f->sample_rate, 0.49), 1.0 / q);
}

bk_status bk_dj_filter_init(bk_dj_filter *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_DJ_FILTER_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f);
    return BK_OK;
}

void bk_dj_filter_reset(bk_dj_filter *f) {
    memset(f->ic, 0, sizeof(f->ic));
}

void bk_dj_filter_set_param(bk_dj_filter *f, int param, float value) {
    if (param < 0 || param >= BK_DJ_FILTER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f);
}

float bk_dj_filter_get_param(const bk_dj_filter *f, int param) {
    if (param < 0 || param >= BK_DJ_FILTER_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

void bk_dj_filter_tick(bk_dj_filter *f, float *l, float *r) {
    float *io[2] = { l, r };
    const double k = f->coef[DSP_SVF_K];
    for (int ch = 0; ch < 2; ch++) {
        double in = (double)*io[ch];
        double v1, v2;
        dsp_svf_tick(f->coef, f->ic[ch], in, &v1, &v2);
        if (f->bypass) continue;
        *io[ch] = (float)(f->lowpass ? v2 : in - k * v1 - v2);
    }
}

void bk_dj_filter_process(bk_dj_filter *f, const float *in_l, const float *in_r,
                          float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_dj_filter_tick(f, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_dj_filter_init((bk_dj_filter *)u, sr);
}
static void  g_reset(void *u) { bk_dj_filter_reset((bk_dj_filter *)u); }
static void  g_set(void *u, int p, float v) { bk_dj_filter_set_param((bk_dj_filter *)u, p, v); }
static float g_get(const void *u, int p) { return bk_dj_filter_get_param((const bk_dj_filter *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_dj_filter_process((bk_dj_filter *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_dj_filter_class = {
    .id = "dj_filter",
    .name = "DJ Filter",
    .category = "filter",
    .description = "One-knob stereo sweep filter: turn left for lowpass, right for "
        "highpass, centre for bypass. The classic transition tool.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_DJ_FILTER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_dj_filter),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
