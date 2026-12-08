/*
 * bk_tape — see include/bekkr/tape.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (p = value / 100):
 *   drive, wow, mix = p.
 *   tone = 20000 · 0.1^p Hz (the old tone knob swept the lowpass
 *          exponentially from 20 kHz down to 2 kHz; the old default 25
 *          is ~11247 Hz).
 *
 * Sample-rate notes: the scrape noise is white noise through an 8 Hz
 * one-pole, whose output level falls as the sample rate rises; its gain
 * (70 at 44.1 kHz, ~unit RMS) is scaled by sqrt(rate / 44.1 kHz) to keep
 * the same wobble. The 18 kHz decimation lowpass of the 2× oversampler
 * is capped at 0.45 × the oversampled rate for very low sample rates.
 * Delay-line length (1024 samples at 44.1 kHz in the original) is
 * doubled here and the tap clamped inside it; the original could wrap
 * only on an extreme noise excursion that does not occur in practice.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/tape.h"

#define BUF_LEN_REF   2048.0
#define BASE_MS       4.0
#define WOW_HZ        0.7
#define FLUTTER_HZ    6.0
#define SCRAPE_HZ     8.0
#define SCRAPE_GAIN   70.0     /* at 44.1 kHz */
#define DEFAULT_SEED  0x9E3779B9u

static const bk_param_info k_params[BK_TAPE_NUM_PARAMS] = {
    { "drive", "Drive", "",
      "Saturation into the tape: harmonic thickness and gentle "
      "compression. 0 is transparent.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "tone", "Tone", "Hz",
      "Top-end cutoff: 20 kHz is fresh tape, 2 kHz a dark old cassette.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 2000.0f, 20000.0f, 11246.827f, 0, NULL },
    { "wow", "Wow", "",
      "Transport wobble: slow drift plus random scrape. 0 is a steady "
      "machine, 1 a tired, warbling one.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is fully through the tape.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

/* 2× oversampled tanh: Hermite-midpoint upsample, saturate both
 * sub-samples, Butterworth decimation lowpass. One sample of latency.
 * hist[0] is the newest input. */
static inline double sat_os(const bk_tape *t, double x, double *hist, double *lp) {
    double p0 = hist[2], p1 = hist[1], p2 = hist[0];
    double sub[2] = { (-p0 + 9.0 * p1 + 9.0 * p2 - x) / 16.0, p2 };
    hist[2] = p1; hist[1] = p2; hist[0] = x;
    double y = 0.0;
    for (int k = 0; k < 2; k++) {
        double s = (tanh(sub[k] * t->drive_gain + t->bias) - t->tb) * t->inorm;
        double v1 = lp[0], v2 = lp[1];
        y = t->os_b[0] * s + v1;
        lp[0] = t->os_b[1] * s - t->os_a[0] * y + v2;
        lp[1] = t->os_b[2] * s - t->os_a[1] * y;
    }
    return y;
}

static void update_derived(bk_tape *t) {
    double drive_n = t->params[BK_TAPE_DRIVE];
    /* 1..6× into the tanh, normalized for small-signal unity; the bias
     * adds even harmonics. */
    t->drive_gain = 1.0 + drive_n * 5.0;
    t->bias = 0.1 * drive_n;
    t->tb = tanh(t->bias);
    t->inorm = 1.0 / (t->drive_gain * (1.0 - t->tb * t->tb));
    t->lp_alpha = exp(-BK_TWO_PI * (double)t->params[BK_TAPE_TONE] / t->sample_rate);
}

static size_t line_bytes(float sample_rate) {
    return bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

size_t bk_tape_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return 2 * line_bytes(sample_rate);
}

bk_status bk_tape_init(bk_tape *t, float sample_rate, void *memory, size_t memory_size) {
    if (!t || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_tape_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(t, 0, sizeof(*t));
    double sr = sample_rate;
    t->sample_rate = sr;
    t->buf_len = bk_scale_len(BUF_LEN_REF, sr);
    bk_arena arena = { (unsigned char *)memory, memory_size };
    t->buf_l = (float *)bk_arena_take(&arena, (size_t)t->buf_len * sizeof(float));
    t->buf_r = (float *)bk_arena_take(&arena, (size_t)t->buf_len * sizeof(float));

    /* Decimation lowpass: Butterworth biquad (R. Bristow-Johnson's audio
     * EQ cookbook formulae) at 18 kHz, at the 2× rate. */
    double fc = 18000.0;
    if (fc > 0.45 * 2.0 * sr) fc = 0.45 * 2.0 * sr;
    double omega = BK_TWO_PI * fc / (2.0 * sr);
    double cs = cos(omega), sn = sin(omega);
    double alpha = sn / (2.0 * 0.7071067811865476);
    double a0 = 1.0 + alpha;
    t->os_b[0] = ((1.0 - cs) / 2.0) / a0;
    t->os_b[1] = (1.0 - cs) / a0;
    t->os_b[2] = ((1.0 - cs) / 2.0) / a0;
    t->os_a[0] = (-2.0 * cs) / a0;
    t->os_a[1] = (1.0 - alpha) / a0;

    t->scrape_k = 1.0 - exp(-BK_TWO_PI * SCRAPE_HZ / sr);
    t->scrape_gain = SCRAPE_GAIN * sqrt(sr / BK_REF_RATE);
    t->seed = DEFAULT_SEED;

    for (int i = 0; i < BK_TAPE_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    update_derived(t);
    bk_tape_reset(t);
    return BK_OK;
}

void bk_tape_reset(bk_tape *t) {
    memset(t->buf_l, 0, (size_t)t->buf_len * sizeof(float));
    memset(t->buf_r, 0, (size_t)t->buf_len * sizeof(float));
    t->write = 0;
    t->lp_l = t->lp_r = 0.0;
    t->wow_phase = t->flutter_phase = 0.0;
    memset(t->os_x, 0, sizeof(t->os_x));
    memset(t->os_lp, 0, sizeof(t->os_lp));
    t->scrape = 0.0;
    t->rng = t->seed;
}

void bk_tape_seed(bk_tape *t, uint32_t seed) {
    t->seed = seed ? seed : DEFAULT_SEED;  /* xorshift needs a nonzero state */
    t->rng = t->seed;
}

void bk_tape_set_param(bk_tape *t, int param, float value) {
    if (param < 0 || param >= BK_TAPE_NUM_PARAMS) return;
    t->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(t);
}

float bk_tape_get_param(const bk_tape *t, int param) {
    if (param < 0 || param >= BK_TAPE_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

void bk_tape_tick(bk_tape *t, float *l, float *r) {
    const double sr = t->sample_rate;
    const int len = t->buf_len;
    double drive_n = t->params[BK_TAPE_DRIVE];
    double wow_n = t->params[BK_TAPE_WOW];
    double mix = t->params[BK_TAPE_MIX];

    /* Scrape: xorshift32 noise through an 8 Hz one-pole. */
    uint32_t x = t->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    t->rng = x;
    double noise = (double)(x & 0xFFFFFF) / 8388608.0 - 1.0;
    t->scrape += t->scrape_k * (noise - t->scrape);

    /* Wow is a slow sine; flutter is mostly scrape with a little 6 Hz
     * sine: a pure sine reads as vibrato. Both channels share it. */
    double lfo_w = sin(BK_TWO_PI * t->wow_phase);
    double lfo_f = sin(BK_TWO_PI * t->flutter_phase);
    double scrape = t->scrape * t->scrape_gain;
    double mod_ms = 1.5 * wow_n * lfo_w + 0.4 * wow_n * (0.35 * lfo_f + 0.65 * scrape);
    double delay = (BASE_MS + mod_ms) * 0.001 * sr;
    if (delay < 1.0) delay = 1.0;
    if (delay > (double)(len - 4)) delay = (double)(len - 4);

    double dry_l = (double)*l, dry_r = (double)*r;

    /* Saturation blended in by drive; the linear part uses the one-
     * sample-old input to stay aligned with the oversampler. */
    double lin_l = t->os_x[0][0], lin_r = t->os_x[1][0];
    double os_l = sat_os(t, dry_l, t->os_x[0], t->os_lp[0]);
    double os_r = sat_os(t, dry_r, t->os_x[1], t->os_lp[1]);
    double sat_l = (1.0 - drive_n) * lin_l + drive_n * os_l;
    double sat_r = (1.0 - drive_n) * lin_r + drive_n * os_r;

    /* Tape can't hold the highs. */
    double a = t->lp_alpha;
    t->lp_l = a * t->lp_l + (1.0 - a) * sat_l;
    t->lp_r = a * t->lp_r + (1.0 - a) * sat_r;

    t->buf_l[t->write] = (float)t->lp_l;
    t->buf_r[t->write] = (float)t->lp_r;
    double tap = (double)t->write - delay;
    while (tap < 0.0) tap += (double)len;
    while (tap >= (double)len) tap -= (double)len;
    double wet_l = bk_ring_hermite(t->buf_l, len, tap);
    double wet_r = bk_ring_hermite(t->buf_r, len, tap);
    if (++t->write >= len) t->write = 0;

    t->wow_phase += WOW_HZ / sr;
    if (t->wow_phase >= 1.0) t->wow_phase -= 1.0;
    t->flutter_phase += FLUTTER_HZ / sr;
    if (t->flutter_phase >= 1.0) t->flutter_phase -= 1.0;

    *l = (float)(dry_l * (1.0 - mix) + wet_l * mix);
    *r = (float)(dry_r * (1.0 - mix) + wet_r * mix);
}

void bk_tape_process(bk_tape *t, const float *in_l, const float *in_r,
                     float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_tape_tick(t, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_tape_init((bk_tape *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_tape_reset((bk_tape *)u); }
static void  g_set(void *u, int p, float v) { bk_tape_set_param((bk_tape *)u, p, v); }
static float g_get(const void *u, int p) { return bk_tape_get_param((const bk_tape *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_tape_process((bk_tape *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_tape_class = {
    .id = "tape",
    .name = "Tape",
    .category = "distortion",
    .description = "Tape machine character for a stereo bus: saturation warmth, a softened "
        "top end and the wow, flutter and scrape of a worn transport.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_TAPE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_tape),
    .memory_size = bk_tape_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
