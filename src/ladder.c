/*
 * bk_ladder — see include/bekkr/ladder.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/ladder.h"

static const char *const k_slope_choices[] = { "12 dB", "24 dB" };

static const bk_param_info k_params[BK_LADDER_NUM_PARAMS] = {
    { "cutoff", "Cutoff", "Hz",
      "Corner frequency. Sweep it for the classic filter move.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 20.0f, 20000.0f, 1550.0f, 0, NULL },
    { "resonance", "Resonance", "",
      "Emphasis at the cutoff, from polite to a self-oscillating whistle "
      "near 1. Thins the low end as it rises.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "drive", "Drive", "dB",
      "Input gain into the saturating stages. Output is compensated, so "
      "drive changes the character more than the level.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 20.0f, 0.0f, 0, NULL },
    { "slope", "Slope", "",
      "12 dB (two stages, brighter and gentler) or 24 dB (four stages, "
      "darker and squelchier).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 2, k_slope_choices },
};

static void update_derived(bk_ladder *f, int param) {
    const int all = param < 0;
    if (all || param == BK_LADDER_CUTOFF) {
        double cutoff = f->params[BK_LADDER_CUTOFF];
        double nyq_guard = 0.49 * f->sample_rate;
        if (cutoff > nyq_guard) cutoff = nyq_guard;
        /* Frequency correction for the one-pole cascade's detuning. */
        double fc = cutoff * 1.16 / f->sample_rate;
        f->g = 1.0 - exp(-BK_TWO_PI * fc);
    }
    f->k = 4.0 * (double)f->params[BK_LADDER_RESONANCE];
    if (all || param == BK_LADDER_DRIVE)
        f->drive = pow(10.0, (double)f->params[BK_LADDER_DRIVE] / 20.0);
    f->stages = (f->params[BK_LADDER_SLOPE] < 0.5f) ? 2 : 4;
}

bk_status bk_ladder_init(bk_ladder *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_LADDER_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f, -1);
    return BK_OK;
}

void bk_ladder_reset(bk_ladder *f) {
    memset(f->stage, 0, sizeof(f->stage));
    f->fb_delay = 0.0;
}

void bk_ladder_set_param(bk_ladder *f, int param, float value) {
    if (param < 0 || param >= BK_LADDER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f, param);
}

float bk_ladder_get_param(const bk_ladder *f, int param) {
    if (param < 0 || param >= BK_LADDER_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_ladder_tick(bk_ladder *f, float input) {
    /* Fixed per-stage cutoff offsets: a hint of component mismatch. */
    static const double mismatch[4] = { 1.0, 1.001, 0.999, 1.002 };
    const int n = f->stages;
    const double k = f->k;

    /* Global feedback, delayed one sample for stability. */
    double in = (double)input * f->drive;
    double fb_tap = f->stage[n - 1];
    in -= k * f->fb_delay;
    f->fb_delay = fb_tap;
    in = tanh(in);

    for (int s = 0; s < n; s++) {
        double stage_in = (s == 0) ? in : f->stage[s - 1];
        f->stage[s] += f->g * mismatch[s] * (tanh(stage_in) - tanh(f->stage[s]));
    }

    double out = f->stage[n - 1];
    if (f->drive > 1.0) out /= f->drive;
    /* Partial make-up for the bass lost to resonance. */
    out *= 1.0 + k * 0.3;
    return (float)out;
}

void bk_ladder_process(bk_ladder *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_ladder_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_ladder_init((bk_ladder *)u, sr);
}
static void  g_reset(void *u) { bk_ladder_reset((bk_ladder *)u); }
static void  g_set(void *u, int p, float v) { bk_ladder_set_param((bk_ladder *)u, p, v); }
static float g_get(const void *u, int p) { return bk_ladder_get_param((const bk_ladder *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_ladder_process((bk_ladder *)u, in[0], out[0], n);
}

const bk_unit_class bk_ladder_class = {
    .id = "ladder",
    .name = "Ladder Filter",
    .category = "filter",
    .description = "Nonlinear lowpass with saturating stages: warm, slightly dirty, and "
        "resonance that thins the bass on its way to self-oscillation. Drive "
        "leans harder into the grit. The acid filter.",
    .references = "A. Huovilainen, \"Non-linear digital implementation of the Moog ladder "
        "filter\", Proc. DAFx-04, 2004.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_LADDER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_ladder),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
