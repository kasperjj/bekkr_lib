/*
 * bk_stereo_spread — see include/bekkr/stereo_spread.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: amount and size 0..100 → 0..1; bass
 * 0..100 → 0..500 Hz cutoff (plus a fixed 0.5 Hz, so the filter keeps
 * running and its state stays warm at 0).
 */
#include <string.h>

#include "internal.h"
#include "bekkr/stereo_spread.h"

#define LINE_LEN_REF 768   /* samples at 44.1 kHz; longest delay ~745 */
#define AP_GAIN      0.6

/* Stage lengths in seconds at size 1, mutually detuned across chains. */
static const double k_len_a[BK_STEREO_SPREAD_STAGES] = { 0.0043, 0.0097, 0.0169 };
static const double k_len_b[BK_STEREO_SPREAD_STAGES] = { 0.0061, 0.0127, 0.0151 };

static const bk_param_info k_params[BK_STEREO_SPREAD_NUM_PARAMS] = {
    { "amount", "Amount", "",
      "How much width is created. 0 leaves the signal untouched.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "size", "Size", "",
      "Character of the width: low values are tight and close, high "
      "values roomy and diffuse. Glides smoothly when swept.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "bass", "Bass Lock", "Hz",
      "Below roughly this frequency the added width is removed, keeping "
      "the low end centered and punchy.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 500.0f, 200.0f, 0, NULL },
};

static void update_derived(bk_stereo_spread *s) {
    double sr = s->sample_rate;
    s->gain = (double)s->params[BK_STEREO_SPREAD_AMOUNT] * 0.9;
    double scale = 0.1 + 0.9 * (double)s->params[BK_STEREO_SPREAD_SIZE];
    for (int i = 0; i < BK_STEREO_SPREAD_STAGES; i++) {
        s->len[0][i] = k_len_a[i] * sr * scale;
        s->len[1][i] = k_len_b[i] * sr * scale;
    }
    double cutoff = (double)s->params[BK_STEREO_SPREAD_BASS] + 0.5;
    s->bass_coef = bk_onepole_hz(cutoff, sr);
}

size_t bk_stereo_spread_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t one = bk_align16((size_t)bk_scale_len(LINE_LEN_REF, sample_rate) * sizeof(float));
    return 2 * BK_STEREO_SPREAD_STAGES * one;
}

bk_status bk_stereo_spread_init(bk_stereo_spread *s, float sample_rate, void *memory,
                                size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_stereo_spread_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->line_len = bk_scale_len(LINE_LEN_REF, sample_rate);
    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < BK_STEREO_SPREAD_STAGES; i++)
            s->lines[c][i].buf = (float *)bk_arena_take(&arena,
                (size_t)s->line_len * sizeof(float));
    for (int i = 0; i < BK_STEREO_SPREAD_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s);
    bk_stereo_spread_reset(s);
    return BK_OK;
}

void bk_stereo_spread_reset(bk_stereo_spread *s) {
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < BK_STEREO_SPREAD_STAGES; i++) {
            memset(s->lines[c][i].buf, 0, (size_t)s->line_len * sizeof(float));
            s->lines[c][i].pos = 0;
        }
    s->bass_lp = 0.0;
}

void bk_stereo_spread_set_param(bk_stereo_spread *s, int param, float value) {
    if (param < 0 || param >= BK_STEREO_SPREAD_NUM_PARAMS) return;
    s->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(s);
}

float bk_stereo_spread_get_param(const bk_stereo_spread *s, int param) {
    if (param < 0 || param >= BK_STEREO_SPREAD_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

/* Schroeder allpass with a linearly interpolated fractional delay. */
static inline double line_ap(bk_stereo_spread_line *ln, int len, double in, double delay) {
    int whole = (int)delay;
    double tap = (double)ln->pos - (double)whole - (delay - (double)whole);
    while (tap < 0.0) tap += (double)len;
    while (tap >= (double)len) tap -= (double)len;
    int i0 = (int)floor(tap);
    int i1 = i0 + 1; if (i1 >= len) i1 = 0;
    double f = tap - (double)i0;
    double v = (1.0 - f) * (double)ln->buf[i0] + f * (double)ln->buf[i1];
    double w = in + AP_GAIN * v;
    ln->buf[ln->pos] = (float)w;
    if (++ln->pos >= len) ln->pos = 0;
    return -AP_GAIN * w + v;
}

void bk_stereo_spread_tick(bk_stereo_spread *s, float *l, float *r) {
    double in_l = *l, in_r = *r;
    double mid = (in_l + in_r) * 0.5;

    double a = mid, b = mid;
    for (int i = 0; i < BK_STEREO_SPREAD_STAGES; i++) {
        a = line_ap(&s->lines[0][i], s->line_len, a, s->len[0][i]);
        b = line_ap(&s->lines[1][i], s->line_len, b, s->len[1][i]);
    }
    double d = 0.5 * (a - b);

    /* Bass lock: subtract a lowpass of the synthetic side. */
    s->bass_lp += s->bass_coef * (d - s->bass_lp);
    d -= s->bass_lp;

    /* Anti-phase add: the mono sum is exactly unchanged. */
    *l = (float)(in_l + s->gain * d);
    *r = (float)(in_r - s->gain * d);
}

void bk_stereo_spread_process(bk_stereo_spread *s, const float *in_l, const float *in_r,
                              float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_stereo_spread_tick(s, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_stereo_spread_init((bk_stereo_spread *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_stereo_spread_reset((bk_stereo_spread *)u); }
static void  g_set(void *u, int p, float v) {
    bk_stereo_spread_set_param((bk_stereo_spread *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_stereo_spread_get_param((const bk_stereo_spread *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_stereo_spread_process((bk_stereo_spread *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_stereo_spread_class = {
    .id = "stereo_spread",
    .name = "Stereo Spread",
    .category = "stereo",
    .description = "Creates stereo width from mono by placing frequency regions "
        "alternately wider, with no wobble, tail or echo. Folds back to mono exactly.",
    .references = "M. R. Schroeder, \"An artificial stereophonic effect obtained from a "
        "single audio signal\", J. Audio Eng. Soc. 6, 1958. R. Orban, \"A rational "
        "technique for synthesizing pseudo-stereo from monophonic sources\", J. Audio "
        "Eng. Soc. 18, 1970.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_STEREO_SPREAD_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_stereo_spread),
    .memory_size = bk_stereo_spread_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
