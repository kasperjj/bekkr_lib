/*
 * bk_filter_bank — see include/bekkr/filter_bank.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls:
 *   band1..8 = g/100
 *   q        = 2 + 0.18 · width (default 50 → 11)
 *   emphasis = resonance/100, output gain 0.3 + 1.7 · emphasis
 * Band centres above 0.45·sample rate are pulled down to it (only the
 * 10240 Hz band, and only below ~22.8 kHz).
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/filter_bank.h"

static const double k_freqs[BK_FILTER_BANK_BANDS] = {
    80.0, 160.0, 320.0, 640.0, 1280.0, 2560.0, 5120.0, 10240.0
};

#define BAND(n, hz) \
    { "band" #n, "Band " #n " (" hz ")", "", \
      "Level of the band centred at " hz ".", \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL }

static const bk_param_info k_params[BK_FILTER_BANK_NUM_PARAMS] = {
    BAND(1, "80 Hz"), BAND(2, "160 Hz"), BAND(3, "320 Hz"), BAND(4, "640 Hz"),
    BAND(5, "1280 Hz"), BAND(6, "2560 Hz"), BAND(7, "5120 Hz"), BAND(8, "10240 Hz"),
    { "q", "Q", "",
      "Sharpness of every band, from broad colour to narrow, ringing peaks.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 2.0f, 20.0f, 11.0f, 0, NULL },
    { "emphasis", "Emphasis", "",
      "Overall output level of the bank, from subtle to intense.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

float bk_filter_bank_band_frequency(int i) {
    if (i < 0 || i >= BK_FILTER_BANK_BANDS) return 0.0f;
    return (float)k_freqs[i];
}

static void update_derived(bk_filter_bank *f) {
    double inv_q = 1.0 / (double)f->params[BK_FILTER_BANK_Q];
    for (int b = 0; b < BK_FILTER_BANK_BANDS; b++) dsp_svf_make(f->coef[b], f->g[b], inv_q);
}

bk_status bk_filter_bank_init(bk_filter_bank *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int b = 0; b < BK_FILTER_BANK_BANDS; b++)
        f->g[b] = dsp_svf_g(k_freqs[b], sample_rate, 0.45);
    for (int i = 0; i < BK_FILTER_BANK_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f);
    return BK_OK;
}

void bk_filter_bank_reset(bk_filter_bank *f) {
    memset(f->ic, 0, sizeof(f->ic));
}

void bk_filter_bank_set_param(bk_filter_bank *f, int param, float value) {
    if (param < 0 || param >= BK_FILTER_BANK_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    if (param == BK_FILTER_BANK_Q) update_derived(f);
}

float bk_filter_bank_get_param(const bk_filter_bank *f, int param) {
    if (param < 0 || param >= BK_FILTER_BANK_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_filter_bank_tick(bk_filter_bank *f, float input) {
    double in = (double)input;
    double out = 0.0;
    for (int b = 0; b < BK_FILTER_BANK_BANDS; b++) {
        double v1, v2;
        dsp_svf_tick(f->coef[b], f->ic[b], in, &v1, &v2);
        out += (v1 * f->coef[b][DSP_SVF_K]) * (double)f->params[BK_FILTER_BANK_BAND1 + b];
    }
    double emphasis = 0.3 + (double)f->params[BK_FILTER_BANK_EMPHASIS] * 1.7;
    return (float)(out * emphasis);
}

void bk_filter_bank_process(bk_filter_bank *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_filter_bank_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_filter_bank_init((bk_filter_bank *)u, sr);
}
static void  g_reset(void *u) { bk_filter_bank_reset((bk_filter_bank *)u); }
static void  g_set(void *u, int p, float v) { bk_filter_bank_set_param((bk_filter_bank *)u, p, v); }
static float g_get(const void *u, int p) { return bk_filter_bank_get_param((const bk_filter_bank *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_filter_bank_process((bk_filter_bank *)u, in[0], out[0], n);
}

const bk_unit_class bk_filter_bank_class = {
    .id = "filter_bank",
    .name = "Filter Bank",
    .category = "filter",
    .description = "Eight octave-spaced resonant bandpasses (80 Hz to 10 kHz) with a gain "
        "per band. Modulate the bands separately for shifting spectral textures.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_FILTER_BANK_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_filter_bank),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
