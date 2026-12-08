/*
 * bk_spectral_drift — see include/bekkr/spectral_drift.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: b0..b7 (now band1..band8) and mix 0..100
 * → 0..1; rate 0..100 → 0.005·100^(rate/100) Hz.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/spectral_drift.h"

#define Q 1.5

static const double k_freqs[BK_SPECTRAL_DRIFT_BANDS] = {
    80.0, 160.0, 320.0, 640.0, 1280.0, 2560.0, 5120.0, 10240.0
};

#define BAND(n, hz)                                                               \
    { "band" #n, hz, "",                                                          \
      "How far the octave band around " hz " swings left and right. 0 pins it "   \
      "to the center, 1 lets it travel fully to each side.",                      \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL }

static const bk_param_info k_params[BK_SPECTRAL_DRIFT_NUM_PARAMS] = {
    BAND(1, "80 Hz"), BAND(2, "160 Hz"), BAND(3, "320 Hz"), BAND(4, "640 Hz"),
    BAND(5, "1.3 kHz"), BAND(6, "2.6 kHz"), BAND(7, "5.1 kHz"), BAND(8, "10 kHz"),
    { "rate", "Rate", "Hz",
      "Speed of the wave rolling through the spectrum, from a 200-second "
      "drift to a 2-second sweep.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.005f, 0.5f, 0.05f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};
#undef BAND

static void update_derived(bk_spectral_drift *d) {
    d->phase_inc = (double)d->params[BK_SPECTRAL_DRIFT_RATE] / d->sample_rate;
}

bk_status bk_spectral_drift_init(bk_spectral_drift *d, float sample_rate) {
    if (!d || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    const double k = 1.0 / Q;
    for (int b = 0; b < BK_SPECTRAL_DRIFT_BANDS; b++) {
        double hz = k_freqs[b];
        if (hz > 0.49 * d->sample_rate) hz = 0.49 * d->sample_rate;
        double g = tan(BK_PI * hz / d->sample_rate);
        d->a1[b] = 1.0 / (1.0 + g * (g + k));
        d->a2[b] = g * d->a1[b];
        d->a3[b] = g * d->a2[b];
    }
    for (int i = 0; i < BK_SPECTRAL_DRIFT_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    return BK_OK;
}

void bk_spectral_drift_reset(bk_spectral_drift *d) {
    memset(d->ic1, 0, sizeof(d->ic1));
    memset(d->ic2, 0, sizeof(d->ic2));
    d->phase = 0.0;
}

void bk_spectral_drift_set_param(bk_spectral_drift *d, int param, float value) {
    if (param < 0 || param >= BK_SPECTRAL_DRIFT_NUM_PARAMS) return;
    d->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(d);
}

float bk_spectral_drift_get_param(const bk_spectral_drift *d, int param) {
    if (param < 0 || param >= BK_SPECTRAL_DRIFT_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

void bk_spectral_drift_tick(bk_spectral_drift *d, float *l, float *r) {
    const double k = 1.0 / Q;
    double dry_l = *l, dry_r = *r;
    double mono = (dry_l + dry_r) * 0.5;
    double wet_l = 0.0, wet_r = 0.0, band_sum = 0.0;

    for (int b = 0; b < BK_SPECTRAL_DRIFT_BANDS; b++) {
        double v3 = mono - d->ic2[b];
        double v1 = d->a1[b] * d->ic1[b] + d->a2[b] * v3;
        double v2 = d->ic2[b] + d->a2[b] * d->ic1[b] + d->a3[b] * v3;
        d->ic1[b] = 2.0 * v1 - d->ic1[b];
        d->ic2[b] = 2.0 * v2 - d->ic2[b];
        double band = k * v1;   /* unity-peak bandpass */
        band_sum += band;

        /* Each band reads the LFO n/8 of a cycle later. */
        double bp = d->phase + (double)b / 8.0;
        if (bp >= 1.0) bp -= 1.0;
        double pan = sin(BK_TWO_PI * bp) * (double)d->params[BK_SPECTRAL_DRIFT_BAND1 + b];
        double angle = (pan + 1.0) * BK_PI * 0.25;   /* 0 .. π/2 */
        wet_l += band * cos(angle);
        wet_r += band * sin(angle);
    }

    /* What the bands miss goes back in the center. */
    double residual = (mono - band_sum) * 0.7071067811865476;
    wet_l += residual;
    wet_r += residual;

    d->phase += d->phase_inc;
    if (d->phase >= 1.0) d->phase -= 1.0;

    double mix = d->params[BK_SPECTRAL_DRIFT_MIX];
    *l = (float)((1.0 - mix) * dry_l + mix * wet_l);
    *r = (float)((1.0 - mix) * dry_r + mix * wet_r);
}

void bk_spectral_drift_process(bk_spectral_drift *d, const float *in_l, const float *in_r,
                               float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_spectral_drift_tick(d, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    (void)mem; (void)size;
    return bk_spectral_drift_init((bk_spectral_drift *)u, sr);
}
static void  g_reset(void *u) { bk_spectral_drift_reset((bk_spectral_drift *)u); }
static void  g_set(void *u, int p, float v) {
    bk_spectral_drift_set_param((bk_spectral_drift *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_spectral_drift_get_param((const bk_spectral_drift *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_spectral_drift_process((bk_spectral_drift *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_spectral_drift_class = {
    .id = "spectral_drift",
    .name = "Spectral Drift",
    .category = "stereo",
    .description = "Slow stereo motion across the spectrum: eight octave bands drift "
        "left and right on one rolling wave, so the mix breathes side to side. Made "
        "for ambient material.",
    .references = "V. Zavalishin, \"The Art of VA Filter Design\", 2012.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_SPECTRAL_DRIFT_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_spectral_drift),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
