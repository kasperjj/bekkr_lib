/*
 * bk_wavefolder — see include/bekkr/wavefolder.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: drive gain = 1 + k/100·6
 * (1× .. 7×), here in dB (default 30 → 2.8× → 8.94 dB); bias −50..50 →
 * −0.5..0.5; smooth and mix 0..100 → 0..1.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/wavefolder.h"

static const bk_param_info k_params[BK_WAVEFOLDER_NUM_PARAMS] = {
    { "drive", "Drive", "dB",
      "Gain into the folder. Each extra fold past full scale adds another "
      "layer of harmonics.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 16.902f, 8.9432f, 0, NULL },
    { "bias", "Bias", "",
      "DC offset before folding. Off-center folding adds even harmonics "
      "for a hollow, vocal colour.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -0.5f, 0.5f, 0.0f, 0, NULL },
    { "smooth", "Smooth", "",
      "Fold shape: 0 is a hard triangle fold (sharp, harsh), 1 a sine fold "
      "(rounded, bell-like).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is clean, 1 is fully folded.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_wavefolder *w) {
    w->drive = pow(10.0, (double)w->params[BK_WAVEFOLDER_DRIVE] / 20.0);
}

bk_status bk_wavefolder_init(bk_wavefolder *w, float sample_rate) {
    if (!w || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(w, 0, sizeof(*w));
    w->sample_rate = sample_rate;
    for (int i = 0; i < BK_WAVEFOLDER_NUM_PARAMS; i++) w->params[i] = k_params[i].def;
    update_derived(w);
    return BK_OK;
}

void bk_wavefolder_reset(bk_wavefolder *w) {
    (void)w;  /* stateless */
}

void bk_wavefolder_set_param(bk_wavefolder *w, int param, float value) {
    if (param < 0 || param >= BK_WAVEFOLDER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == w->params[param]) return;
    w->params[param] = v;
    update_derived(w);
}

float bk_wavefolder_get_param(const bk_wavefolder *w, int param) {
    if (param < 0 || param >= BK_WAVEFOLDER_NUM_PARAMS) return 0.0f;
    return w->params[param];
}

float bk_wavefolder_tick(bk_wavefolder *w, float input) {
    double smooth = (double)w->params[BK_WAVEFOLDER_SMOOTH];
    double mix = (double)w->params[BK_WAVEFOLDER_MIX];
    double driven = (double)input * w->drive + (double)w->params[BK_WAVEFOLDER_BIAS];

    /* Hard fold by triangle reflection. Bounded: extreme inputs can
     * need many reflections. */
    double hard = driven;
    int max_iter = 32;
    while (max_iter-- > 0 && (hard > 1.0 || hard < -1.0)) {
        if (hard > 1.0) hard = 2.0 - hard;
        else            hard = -2.0 - hard;
    }

    /* Soft fold: naturally bounded, smoother harmonics. */
    double soft = sin(driven * BK_PI * 0.5);

    double folded = hard * (1.0 - smooth) + soft * smooth;
    return (float)((double)input * (1.0 - mix) + folded * mix);
}

void bk_wavefolder_process(bk_wavefolder *w, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_wavefolder_tick(w, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_wavefolder_init((bk_wavefolder *)u, sr);
}
static void  g_reset(void *u) { bk_wavefolder_reset((bk_wavefolder *)u); }
static void  g_set(void *u, int p, float v) { bk_wavefolder_set_param((bk_wavefolder *)u, p, v); }
static float g_get(const void *u, int p) { return bk_wavefolder_get_param((const bk_wavefolder *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_wavefolder_process((bk_wavefolder *)u, in[0], out[0], n);
}

const bk_unit_class bk_wavefolder_class = {
    .id = "wavefolder",
    .name = "Wavefolder",
    .category = "distortion",
    .description = "West-coast style wavefolder: signal driven past full scale folds back "
        "on itself, adding rich, metallic harmonics. Bias adds even harmonics, smooth "
        "goes from sharp triangle folds to rounded sine folds.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_WAVEFOLDER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_wavefolder),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
