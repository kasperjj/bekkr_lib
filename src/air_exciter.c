/*
 * bk_air_exciter — see include/bekkr/air_exciter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs:
 *   freq k → crossover 3000·4^(k/100) Hz        (default 50 → 6000 Hz)
 *   heat k → k/100; lift k → k/100·6 dB          (default 20 → 1.2 dB)
 *   mix  k → k/100
 * The crossover is capped at 0.45 × sample rate so low host rates stay
 * stable; it never binds at 44.1 kHz.
 *
 * Quirk kept: the heat path carries the oversampler's one sample of
 * latency while the dry and lift paths do not, so the excited band sits
 * one sample late. Inaudible as a comb at these frequencies and part of
 * the original voicing.
 */
#include <string.h>

#include "internal.h"
#include "distortion_shared.h"
#include "bekkr/air_exciter.h"

#define SVF_K 1.4142135623730951   /* Q = 0.707 */
#define LIFT_THRESHOLD 0.02        /* ~-34 dBFS */

static const bk_param_info k_params[BK_AIR_EXCITER_NUM_PARAMS] = {
    { "crossover", "Crossover", "Hz",
      "Where the treatment starts. Lower reaches into presence, higher "
      "touches only the air band.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 3000.0f, 12000.0f, 6000.0f, 0, NULL },
    { "heat", "Heat", "",
      "Synthesized harmonics above the crossover: sheen at low settings, "
      "an audible exciter at high ones.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "lift", "Lift", "dB",
      "Most boost given to quiet high-frequency detail (reverb tails, "
      "cymbal decay) so it stays audible. Loud highs are left alone.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 6.0f, 1.2f, 0, NULL },
    { "mix", "Mix", "",
      "Amount of both additions. The dry signal always passes untouched.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_air_exciter *a) {
    double sr = a->sample_rate;
    double fc = (double)a->params[BK_AIR_EXCITER_CROSSOVER];
    if (fc > 0.45 * sr) fc = 0.45 * sr;
    double g = tan(BK_PI * fc / sr);
    a->a1 = 1.0 / (1.0 + g * (g + SVF_K));
    a->a2 = g * a->a1;
    a->a3 = g * a->a2;

    double heat = (double)a->params[BK_AIR_EXCITER_HEAT];
    a->drive = 1.0 + heat * 4.0;
    a->bias = 0.15 * heat;
    a->tb = tanh(a->bias);
    a->inorm = 1.0 / (a->drive * (1.0 - a->tb * a->tb));

    a->gmax = pow(10.0, (double)a->params[BK_AIR_EXCITER_LIFT] / 20.0);
}

bk_status bk_air_exciter_init(bk_air_exciter *a, float sample_rate) {
    if (!a || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(a, 0, sizeof(*a));
    a->sample_rate = sample_rate;
    bk_os_tanh_coef(a->lp, sample_rate);
    a->atk = bk_onepole_tau(0.005, sample_rate);
    a->rel = bk_onepole_tau(0.200, sample_rate);
    a->kg = bk_onepole_tau(0.05, sample_rate);
    for (int i = 0; i < BK_AIR_EXCITER_NUM_PARAMS; i++) a->params[i] = k_params[i].def;
    update_derived(a);
    bk_air_exciter_reset(a);
    return BK_OK;
}

void bk_air_exciter_reset(bk_air_exciter *a) {
    memset(a->split_ic1, 0, sizeof(a->split_ic1));
    memset(a->split_ic2, 0, sizeof(a->split_ic2));
    memset(a->post_ic1, 0, sizeof(a->post_ic1));
    memset(a->post_ic2, 0, sizeof(a->post_ic2));
    memset(a->os_hist, 0, sizeof(a->os_hist));
    memset(a->os_lp, 0, sizeof(a->os_lp));
    a->env = 0.0;
    a->lift_gain = 1.0;
}

void bk_air_exciter_set_param(bk_air_exciter *a, int param, float value) {
    if (param < 0 || param >= BK_AIR_EXCITER_NUM_PARAMS) return;
    a->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(a);
}

float bk_air_exciter_get_param(const bk_air_exciter *a, int param) {
    if (param < 0 || param >= BK_AIR_EXCITER_NUM_PARAMS) return 0.0f;
    return a->params[param];
}

void bk_air_exciter_tick(bk_air_exciter *a, float *l, float *r) {
    const double a1 = a->a1, a2 = a->a2, a3 = a->a3;
    const double heat = (double)a->params[BK_AIR_EXCITER_HEAT];
    const double mix = (double)a->params[BK_AIR_EXCITER_MIX];

    double in[2] = { (double)*l, (double)*r };
    double band[2], excite[2];
    for (int ch = 0; ch < 2; ch++) {
        /* Crossover: SVF highpass. */
        double v3 = in[ch] - a->split_ic2[ch];
        double v1 = a1 * a->split_ic1[ch] + a2 * v3;
        double v2 = a->split_ic2[ch] + a2 * a->split_ic1[ch] + a3 * v3;
        a->split_ic1[ch] = 2.0 * v1 - a->split_ic1[ch];
        a->split_ic2[ch] = 2.0 * v2 - a->split_ic2[ch];
        band[ch] = in[ch] - SVF_K * v1 - v2;

        /* Heat: saturate the band, then highpass the result again. */
        double d = bk_os_tanh(a->lp, a->os_hist[ch], a->os_lp[ch],
                              band[ch], a->drive, a->bias, a->tb, a->inorm);
        double w3 = d - a->post_ic2[ch];
        double w1 = a1 * a->post_ic1[ch] + a2 * w3;
        double w2 = a->post_ic2[ch] + a2 * a->post_ic1[ch] + a3 * w3;
        a->post_ic1[ch] = 2.0 * w1 - a->post_ic1[ch];
        a->post_ic2[ch] = 2.0 * w2 - a->post_ic2[ch];
        excite[ch] = d - SVF_K * w1 - w2;
    }

    /* Lift: stereo-linked upward compression of the band. */
    double pk = fabs(band[0]);
    if (fabs(band[1]) > pk) pk = fabs(band[1]);
    a->env += ((pk > a->env) ? a->atk : a->rel) * (pk - a->env);
    double gtar = 1.0;
    if (a->env < LIFT_THRESHOLD) {
        gtar = sqrt(LIFT_THRESHOLD / (a->env + 1e-9));
        if (gtar > a->gmax) gtar = a->gmax;
        if (gtar < 1.0) gtar = 1.0;
    }
    a->lift_gain += a->kg * (gtar - a->lift_gain);

    for (int ch = 0; ch < 2; ch++) {
        double outv = in[ch]
                    + mix * (0.8 * heat * excite[ch]
                             + (a->lift_gain - 1.0) * band[ch]);
        if (ch) *r = (float)outv; else *l = (float)outv;
    }
}

void bk_air_exciter_process(bk_air_exciter *a, const float *in_l, const float *in_r,
                            float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_air_exciter_tick(a, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    (void)mem; (void)size;
    return bk_air_exciter_init((bk_air_exciter *)u, sr);
}
static void  g_reset(void *u) { bk_air_exciter_reset((bk_air_exciter *)u); }
static void  g_set(void *u, int p, float v) { bk_air_exciter_set_param((bk_air_exciter *)u, p, v); }
static float g_get(const void *u, int p) { return bk_air_exciter_get_param((const bk_air_exciter *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_air_exciter_process((bk_air_exciter *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_air_exciter_class = {
    .id = "air_exciter",
    .name = "Air Exciter",
    .category = "distortion",
    .description = "Adds top-octave sparkle to a mix: synthesized harmonics above a "
        "crossover plus upward compression that keeps quiet high-frequency detail "
        "audible. Dry always passes, so it brightens but never dulls.",
    .references = "R. Bristow-Johnson, \"Cookbook formulae for audio EQ biquad filter "
        "coefficients\". A. Simper, \"Solving the continuous SVF equations using "
        "trapezoidal integration and equivalent currents\", technical paper.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_AIR_EXCITER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_air_exciter),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
