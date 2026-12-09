/*
 * bk_formant_filter — see include/bekkr/formant_filter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original integer controls:
 *   formant1/2 = 100 · 50^(p/127) Hz (defaults 50 → 466.54, 95 → 1865.88)
 *   q          = 5 + 0.25 · width (width 0..100, default 50 → 17.5)
 *   mix        = p/100
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/formant_filter.h"

static const bk_param_info k_params[BK_FORMANT_FILTER_NUM_PARAMS] = {
    { "formant1", "Formant 1", "Hz",
      "Centre of the first resonance. Low values add chest and body.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 100.0f, 5000.0f, 466.5367f, 0, NULL },
    { "formant2", "Formant 2", "Hz",
      "Centre of the second resonance. Moving it against formant 1 is what "
      "makes vowel-like colours.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 100.0f, 5000.0f, 1865.877f, 0, NULL },
    { "q", "Q", "",
      "Sharpness of both resonances, from open and broad to narrow and "
      "vocal.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 5.0f, 30.0f, 17.5f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is the resonances only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_formant_filter *f, int param) {
    const int all = param < 0 || param == BK_FORMANT_FILTER_Q;
    double inv_q = 1.0 / (double)f->params[BK_FORMANT_FILTER_Q];
    for (int i = 0; i < 2; i++) {
        if (!all && param != BK_FORMANT_FILTER_FORMANT1 + i) continue;
        double hz = f->params[BK_FORMANT_FILTER_FORMANT1 + i];
        dsp_svf_make(f->coef[i], dsp_svf_g(hz, f->sample_rate, 0.45), inv_q);
    }
}

bk_status bk_formant_filter_init(bk_formant_filter *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_FORMANT_FILTER_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f, -1);
    return BK_OK;
}

void bk_formant_filter_reset(bk_formant_filter *f) {
    memset(f->ic, 0, sizeof(f->ic));
}

void bk_formant_filter_set_param(bk_formant_filter *f, int param, float value) {
    if (param < 0 || param >= BK_FORMANT_FILTER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f, param);
}

float bk_formant_filter_get_param(const bk_formant_filter *f, int param) {
    if (param < 0 || param >= BK_FORMANT_FILTER_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_formant_filter_tick(bk_formant_filter *f, float input) {
    double in = (double)input;
    double wet = 0.0;
    for (int i = 0; i < 2; i++) {
        double v1, v2;
        dsp_svf_tick(f->coef[i], f->ic[i], in, &v1, &v2);
        wet += v1 * f->coef[i][DSP_SVF_K];   /* Q-normalised bandpass */
    }
    double mix = f->params[BK_FORMANT_FILTER_MIX];
    return (float)(in * (1.0 - mix) + wet * mix);
}

void bk_formant_filter_process(bk_formant_filter *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_formant_filter_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_formant_filter_init((bk_formant_filter *)u, sr);
}
static void  g_reset(void *u) { bk_formant_filter_reset((bk_formant_filter *)u); }
static void  g_set(void *u, int p, float v) { bk_formant_filter_set_param((bk_formant_filter *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_formant_filter_get_param((const bk_formant_filter *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_formant_filter_process((bk_formant_filter *)u, in[0], out[0], n);
}

const bk_unit_class bk_formant_filter_class = {
    .id = "formant_filter",
    .name = "Formant Filter",
    .category = "filter",
    .description = "Two free bandpass resonances at frequencies you choose: vowel-like "
        "colours, body resonances, wah and throat-singing overtones on any source.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_FORMANT_FILTER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_formant_filter),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
