/*
 * bk_flanger — see include/bekkr/flanger.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: rate 0..100 → 0.05·200^(rate/100) Hz,
 * depth 0..100 → 0..8 ms, feedback 0..100 bipolar around 50 →
 * (fb − 50)/50 capped at ±0.95 (the library range is that cap).
 */
#include <string.h>

#include "internal.h"
#include "bekkr/flanger.h"

#define BUF_LEN_REF 1024   /* samples at 44.1 kHz; longest read is ~397 */
#define BASE_DELAY  0.001  /* s */

static const bk_param_info k_params[BK_FLANGER_NUM_PARAMS] = {
    { "rate", "Rate", "Hz",
      "Sweep speed, from a slow 20-second swoosh to a fast warble.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.05f, 10.0f, 0.1443f, 0, NULL },
    { "depth", "Depth", "s",
      "How far the delay sweeps above its 1 ms floor, which sets how "
      "far the notches travel.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 0.008f, 0.004f, 0, NULL },
    { "feedback", "Feedback", "",
      "Resonance of the comb. Positive values ring metallic and "
      "jet-like; negative values sound rounder and hollower; 0 is a "
      "gentle flange.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -0.95f, 0.95f, 0.4f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance. 0.5 gives the deepest notches.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_flanger *f) {
    f->phase_inc = (double)f->params[BK_FLANGER_RATE] / f->sample_rate;
    f->depth_len = (double)f->params[BK_FLANGER_DEPTH] * f->sample_rate;
}

size_t bk_flanger_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

bk_status bk_flanger_init(bk_flanger *f, float sample_rate, void *memory, size_t memory_size) {
    if (!f || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_flanger_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    f->buf = (float *)memory;
    f->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    f->base_len = BASE_DELAY * f->sample_rate;
    for (int i = 0; i < BK_FLANGER_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f);
    bk_flanger_reset(f);
    return BK_OK;
}

void bk_flanger_reset(bk_flanger *f) {
    memset(f->buf, 0, (size_t)f->buf_len * sizeof(float));
    f->write = 0;
    f->phase = 0.0;
}

void bk_flanger_set_param(bk_flanger *f, int param, float value) {
    if (param < 0 || param >= BK_FLANGER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f);
}

float bk_flanger_get_param(const bk_flanger *f, int param) {
    if (param < 0 || param >= BK_FLANGER_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_flanger_tick(bk_flanger *f, float input) {
    double lfo = 0.5 - 0.5 * cos(BK_TWO_PI * f->phase);   /* 0 .. 1 */
    double dly = f->base_len + lfo * f->depth_len;
    if (dly < 1.0) dly = 1.0;
    if (dly > (double)(f->buf_len - 4)) dly = (double)(f->buf_len - 4);

    double rpos = (double)f->write - dly;
    while (rpos < 0.0) rpos += (double)f->buf_len;
    double wet = bk_ring_hermite(f->buf, f->buf_len, rpos);

    /* Feedback from the swept tap, so the resonance follows the comb. */
    double fb = f->params[BK_FLANGER_FEEDBACK];
    f->buf[f->write] = (float)((double)input + fb * wet);
    if (++f->write >= f->buf_len) f->write = 0;

    f->phase += f->phase_inc;
    if (f->phase >= 1.0) f->phase -= 1.0;

    double mix = f->params[BK_FLANGER_MIX];
    return (float)((1.0 - mix) * (double)input + mix * wet);
}

void bk_flanger_process(bk_flanger *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_flanger_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_flanger_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_flanger_init((bk_flanger *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_flanger_reset((bk_flanger *)u); }
static void  g_set(void *u, int p, float v) { bk_flanger_set_param((bk_flanger *)u, p, v); }
static float g_get(const void *u, int p) { return bk_flanger_get_param((const bk_flanger *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_flanger_process((bk_flanger *)u, in[0], out[0], n);
}

const bk_unit_class bk_flanger_class = {
    .id = "flanger",
    .name = "Flanger",
    .category = "modulation",
    .description = "Short modulated delay with feedback: a sweeping comb filter for the "
        "classic jet-engine whoosh, metallic when feedback is positive, hollow when "
        "negative.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_FLANGER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_flanger),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
