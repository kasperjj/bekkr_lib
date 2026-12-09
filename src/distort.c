/*
 * bk_distort — see include/bekkr/distort.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 1..100 drive knob: gain = 1 + k/100·19
 * (1.19× .. 20×), here in dB; the default 20 → 4.8× → 13.62 dB. The
 * range is widened down to 0 dB.
 *
 * Crush mode derives everything from the drive gain, as voiced at
 * 44.1 kHz: hold 1 + ⌊1.5·gain⌋ samples (rescaled to the host rate, so
 * the effective sample rate is 44100 / hold Hz everywhere) and
 * 12 − ⌊gain/2⌋ bits (2..12). Quirk kept: crush mode quantizes the raw
 * input, not the driven signal, so drive only coarsens the steps.
 */
#include <string.h>

#include "internal.h"
#include "dsp_saturate.h"
#include "bekkr/distort.h"

static const char *const k_type_choices[] = { "Soft", "Hard", "Fold", "Crush" };

static const bk_param_info k_params[BK_DISTORT_NUM_PARAMS] = {
    { "type", "Type", "",
      "Soft: driven-amp warmth that compresses as it clips. Hard: straight "
      "clipping, buzzy and aggressive. Fold: wavefolding, hollow and "
      "metallic. Crush: bit reduction and downsampling, digital grit.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 0.0f, 4, k_type_choices },
    { "drive", "Drive", "dB",
      "How hard it hits. In crush mode, more drive means fewer bits and a "
      "lower sample rate.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 26.0206f, 13.6248f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is clean, 1 is fully distorted. In between gives "
      "parallel grit.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_distort *d) {
    d->drive = pow(10.0, (double)d->params[BK_DISTORT_DRIVE] / 20.0);
    int hold = 1 + (int)(d->drive * 1.5);
    d->hold_period = (double)hold * d->sample_rate / BK_REF_RATE;
    if (d->hold_period < 1.0) d->hold_period = 1.0;
    int bits = 12 - (int)(d->drive * 0.5);
    if (bits < 2)  bits = 2;
    if (bits > 12) bits = 12;
    d->levels = (double)(1 << bits);
}

bk_status bk_distort_init(bk_distort *d, float sample_rate) {
    if (!d || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    for (int i = 0; i < BK_DISTORT_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    return BK_OK;
}

void bk_distort_reset(bk_distort *d) {
    d->hold_pos = 0.0;
    d->held = 0.0f;
}

void bk_distort_set_param(bk_distort *d, int param, float value) {
    if (param < 0 || param >= BK_DISTORT_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    update_derived(d);
}

float bk_distort_get_param(const bk_distort *d, int param) {
    if (param < 0 || param >= BK_DISTORT_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

float bk_distort_tick(bk_distort *d, float input) {
    double in = (double)input;
    double driven = d->drive * in;
    double mix = (double)d->params[BK_DISTORT_MIX];
    double y;

    switch ((int)d->params[BK_DISTORT_TYPE]) {
    case BK_DISTORT_SOFT: {
        double c = driven;
        if (c > 1.0)  c = 1.0;
        if (c < -1.0) c = -1.0;
        y = (c - (c * c * c) / 3.0) * 1.5;
        break;
    }
    case BK_DISTORT_HARD:
        y = driven;
        if (y > 1.0)  y = 1.0;
        if (y < -1.0) y = -1.0;
        break;
    case BK_DISTORT_FOLD:
        y = sin(driven * BK_PI * 0.5);
        break;
    default: /* BK_DISTORT_CRUSH */
        if (dsp_hold_due(&d->hold_pos, d->hold_period))
            d->held = (float)(round(in * d->levels) / d->levels);
        y = (double)d->held;
        break;
    }
    return (float)(in * (1.0 - mix) + y * mix);
}

void bk_distort_process(bk_distort *d, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_distort_tick(d, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_distort_init((bk_distort *)u, sr);
}
static void  g_reset(void *u) { bk_distort_reset((bk_distort *)u); }
static void  g_set(void *u, int p, float v) { bk_distort_set_param((bk_distort *)u, p, v); }
static float g_get(const void *u, int p) { return bk_distort_get_param((const bk_distort *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_distort_process((bk_distort *)u, in[0], out[0], n);
}

const bk_unit_class bk_distort_class = {
    .id = "distort",
    .name = "Distortion",
    .category = "distortion",
    .description = "Damage, four ways: soft amp-style clipping, hard clipping, wavefolding "
        "and bitcrushing. Mix blends the wreckage back against the dry signal for "
        "parallel grit.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_DISTORT_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_distort),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
