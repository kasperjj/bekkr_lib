/*
 * bk_noise — see include/bekkr/noise.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original knobs: color 0/1/2 as before; level
 * l (0..100) → l / 100. White noise comes from the shared xorshift
 * generator (dsp_rng.h), uniform in [-1, 1).
 *
 * Output levels: the original scaled every color by 0.3, so white only
 * reached ±0.3 while brown peaked past ±2. Here white is full scale
 * (±level). Pink and brown are Gaussian-like with a crest factor near 5
 * (uniform white's is 1.7), so matching white's RMS would put their
 * peaks past ±2; instead both are scaled to the same RMS, about
 * 0.19 · level, which keeps their peaks near ±level (measured over
 * minutes at 22.05 .. 192 kHz). Relative to the original output that is
 * white × 3.33, pink × 1.47, brown × 0.32.
 *
 * Sample-rate scaling: each leaky integrator's pole p (tuned at
 * 44.1 kHz) becomes p^(44100/sr), keeping its corner frequency, and its
 * input gain is multiplied by sqrt((1 − p') / (1 − p)), keeping its
 * level in the band below the corner. Both are identities at 44.1 kHz.
 */
#include <string.h>

#include "dsp_rng.h"
#include "internal.h"
#include "bekkr/noise.h"

static const double k_pink_pole[3] = { 0.99765, 0.96300, 0.57000 };
static const double k_pink_gain[3] = { 0.0990460, 0.2965164, 1.0526913 };
#define PINK_DIRECT 0.1848
#define BROWN_POLE  0.999
#define BROWN_GAIN  0.05
/* Output scaling per color (see the top comment). */
#define PINK_OUT    0.11
#define BROWN_OUT   0.29

static const char *const k_colors[] = { "white", "pink", "brown" };

static const bk_param_info k_params[BK_NOISE_NUM_PARAMS] = {
    { "color", "Color", "",
      "White (bright hiss), pink (balanced, -3 dB/octave) or brown (deep "
      "rumble, -6 dB/octave).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 3, k_colors },
    { "level", "Level", "",
      "Output level: white peaks at exactly ±level; pink and brown sit at "
      "equal loudness with peaks near ±level.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void rescale_pole(double p, double g, double sr, double *p_out, double *g_out) {
    double ratio = BK_REF_RATE / sr;
    double p2 = (ratio == 1.0) ? p : pow(p, ratio);
    *p_out = p2;
    *g_out = (ratio == 1.0) ? g : g * sqrt((1.0 - p2) / (1.0 - p));
}

bk_status bk_noise_init(bk_noise *n, float sample_rate) {
    if (!n || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(n, 0, sizeof(*n));
    n->sample_rate = sample_rate;
    for (int i = 0; i < BK_NOISE_NUM_PARAMS; i++) n->params[i] = k_params[i].def;
    for (int k = 0; k < 3; k++)
        rescale_pole(k_pink_pole[k], k_pink_gain[k], sample_rate,
                     &n->pink_pole[k], &n->pink_gain[k]);
    rescale_pole(BROWN_POLE, BROWN_GAIN, sample_rate, &n->brown_pole, &n->brown_gain);
    bk_noise_reset(n);
    return BK_OK;
}

void bk_noise_reset(bk_noise *n) {
    n->rng = dsp_rng_seed(n->seed);
    memset(n->pink, 0, sizeof(n->pink));
    n->brown = 0.0;
}

void bk_noise_seed(bk_noise *n, uint32_t seed) {
    n->seed = seed;
    n->rng = dsp_rng_seed(seed);
}

void bk_noise_set_param(bk_noise *n, int param, float value) {
    if (param < 0 || param >= BK_NOISE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == n->params[param]) return;
    n->params[param] = v;
}

float bk_noise_get_param(const bk_noise *n, int param) {
    if (param < 0 || param >= BK_NOISE_NUM_PARAMS) return 0.0f;
    return n->params[param];
}

float bk_noise_tick(bk_noise *n) {
    double w = dsp_rng_bipolar(&n->rng);
    double out;
    switch ((int)n->params[BK_NOISE_COLOR]) {
    case BK_NOISE_PINK:
        for (int k = 0; k < 3; k++)
            n->pink[k] = n->pink_pole[k] * n->pink[k] + w * n->pink_gain[k];
        out = (n->pink[0] + n->pink[1] + n->pink[2] + w * PINK_DIRECT) * PINK_OUT;
        break;
    case BK_NOISE_BROWN:
        n->brown = n->brown * n->brown_pole + w * n->brown_gain;
        out = n->brown * BROWN_OUT;
        break;
    default:
        out = w;
        break;
    }
    return (float)(out * (double)n->params[BK_NOISE_LEVEL]);
}

void bk_noise_process(bk_noise *n, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_noise_tick(n);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_noise_init((bk_noise *)u, sr);
}
static void  g_reset(void *u) { bk_noise_reset((bk_noise *)u); }
static void  g_set(void *u, int p, float v) { bk_noise_set_param((bk_noise *)u, p, v); }
static float g_get(const void *u, int p) { return bk_noise_get_param((const bk_noise *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_noise_process((bk_noise *)u, out[0], n);
}
static void  g_seed(void *u, uint32_t seed) { bk_noise_seed((bk_noise *)u, seed); }

const bk_unit_class bk_noise_class = {
    .id = "noise",
    .name = "Noise",
    .category = "oscillator",
    .description = "Continuous white, pink or brown noise. Envelope it for "
        "percussion, filter it for wind and breath.",
    .references = "P. Kellet, pink noise filter (\"economy\" version), music-dsp "
        "source code archive.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_NOISE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_noise),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
