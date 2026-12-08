/*
 * bk_svf — see include/bekkr/svf.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..127 / 0..100 controls:
 *   cutoff    = 20 · 1000^(freq/127) Hz (default freq 80 → 1551.65 Hz)
 *   resonance = reso/100, Q = 0.5 + 19.5 · resonance
 *   drive     = 20·log10(drive/10) dB (original 10..100 → 1..10×)
 */
#include <string.h>

#include "dsp_filter.h"
#include "bekkr/svf.h"

static const char *const k_modes[] = { "lowpass", "highpass", "bandpass", "notch" };

static const bk_param_info k_params[BK_SVF_NUM_PARAMS] = {
    { "mode", "Mode", "",
      "Lowpass (darkens), highpass (thins), bandpass (keeps a band around "
      "the cutoff) or notch (cuts a band out).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 0.0f, 4, k_modes },
    { "cutoff", "Cutoff", "Hz",
      "Corner frequency. Sweep it with an envelope or LFO for motion.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 20.0f, 20000.0f, 1551.65f, 0, NULL },
    { "resonance", "Resonance", "",
      "Emphasis at the cutoff, from flat to a narrow singing peak near 1.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "drive", "Drive", "dB",
      "Soft saturation before the filter, level-compensated: warms the "
      "tone and rounds peaks rather than making it louder.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 20.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_svf *f, int param) {
    const int all = param < 0;
    if (all || param == BK_SVF_CUTOFF || param == BK_SVF_RESONANCE) {
        double q = 0.5 + (double)f->params[BK_SVF_RESONANCE] * 19.5;
        double g = dsp_svf_g(f->params[BK_SVF_CUTOFF], f->sample_rate, 0.49);
        dsp_svf_make(f->coef, g, 1.0 / q);
    }
    if (all || param == BK_SVF_DRIVE)
        f->drive = pow(10.0, (double)f->params[BK_SVF_DRIVE] / 20.0);
    f->mode = (int)f->params[BK_SVF_MODE];
}

bk_status bk_svf_init(bk_svf *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_SVF_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f, -1);
    return BK_OK;
}

void bk_svf_reset(bk_svf *f) {
    f->ic[0] = f->ic[1] = 0.0;
}

void bk_svf_set_param(bk_svf *f, int param, float value) {
    if (param < 0 || param >= BK_SVF_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f, param);
}

float bk_svf_get_param(const bk_svf *f, int param) {
    if (param < 0 || param >= BK_SVF_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_svf_tick(bk_svf *f, float input) {
    double in = (double)input;
    if (f->drive > 1.0) in = tanh(in * f->drive) / f->drive;
    double v1, v2;
    dsp_svf_tick(f->coef, f->ic, in, &v1, &v2);
    const double k = f->coef[DSP_SVF_K];
    double out;
    switch (f->mode) {
    default:
    case BK_SVF_LOWPASS:  out = v2; break;
    case BK_SVF_HIGHPASS: out = in - k * v1 - v2; break;
    case BK_SVF_BANDPASS: out = v1; break;
    case BK_SVF_NOTCH:    out = in - k * v1; break;
    }
    return (float)out;
}

void bk_svf_process(bk_svf *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_svf_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_svf_init((bk_svf *)u, sr);
}
static void  g_reset(void *u) { bk_svf_reset((bk_svf *)u); }
static void  g_set(void *u, int p, float v) { bk_svf_set_param((bk_svf *)u, p, v); }
static float g_get(const void *u, int p) { return bk_svf_get_param((const bk_svf *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_svf_process((bk_svf *)u, in[0], out[0], n);
}

const bk_unit_class bk_svf_class = {
    .id = "svf",
    .name = "State-Variable Filter",
    .category = "filter",
    .description = "Clean, accurate lowpass, highpass, bandpass or notch with resonance "
        "up to a singing peak and optional soft drive. The default tone-shaping "
        "filter.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_SVF_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_svf),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
