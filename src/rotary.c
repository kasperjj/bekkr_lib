/*
 * bk_rotary — see include/bekkr/rotary.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: speed 0..100 → 0.3·(8/0.3)^(speed/100) Hz;
 * depth and mix 0..100 → 0..1.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/rotary.h"

#define BUF_LEN_REF 2048   /* samples at 44.1 kHz; longest read is ~882 */
#define BASE_DELAY  0.015  /* s */
#define SWING       0.005  /* s, at full depth */

static const bk_param_info k_params[BK_ROTARY_NUM_PARAMS] = {
    { "speed", "Speed", "Hz",
      "Rotation rate: slow chorale swirl at the bottom, fast tremolo "
      "shimmer at the top. Sweep it for spin-up and spin-down.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.3f, 8.0f, 0.8034f, 0, NULL },
    { "depth", "Depth", "",
      "How hard the speaker leans: amount of both the pitch wobble and "
      "the volume tremolo.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance. Partial mixes add a chorus-like doubling.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_rotary *r) {
    r->phase_inc = (double)r->params[BK_ROTARY_SPEED] / r->sample_rate;
}

size_t bk_rotary_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

bk_status bk_rotary_init(bk_rotary *r, float sample_rate, void *memory, size_t memory_size) {
    if (!r || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_rotary_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(r, 0, sizeof(*r));
    r->sample_rate = sample_rate;
    r->buf = (float *)memory;
    r->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    r->base_len = BASE_DELAY * r->sample_rate;
    r->swing_len = SWING * r->sample_rate;
    for (int i = 0; i < BK_ROTARY_NUM_PARAMS; i++) r->params[i] = k_params[i].def;
    update_derived(r);
    bk_rotary_reset(r);
    return BK_OK;
}

void bk_rotary_reset(bk_rotary *r) {
    memset(r->buf, 0, (size_t)r->buf_len * sizeof(float));
    r->write = 0;
    r->phase = 0.0;
}

void bk_rotary_set_param(bk_rotary *r, int param, float value) {
    if (param < 0 || param >= BK_ROTARY_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == r->params[param]) return;
    r->params[param] = v;
    update_derived(r);
}

float bk_rotary_get_param(const bk_rotary *r, int param) {
    if (param < 0 || param >= BK_ROTARY_NUM_PARAMS) return 0.0f;
    return r->params[param];
}

float bk_rotary_tick(bk_rotary *r, float input) {
    r->buf[r->write] = input;

    /* The LFO advances before it is read. */
    r->phase += r->phase_inc;
    if (r->phase >= 1.0) r->phase -= 1.0;
    double angle = r->phase * BK_TWO_PI;
    double lfo_pitch = sin(angle);                /* Doppler */
    double lfo_amp = sin(angle + BK_PI * 0.5);    /* tremolo, 90° later */

    double depth = r->params[BK_ROTARY_DEPTH];
    double tap = (double)r->write - (r->base_len + lfo_pitch * r->swing_len * depth);
    while (tap < 0.0) tap += (double)r->buf_len;
    double wet = bk_ring_hermite(r->buf, r->buf_len, tap);
    wet *= 1.0 + lfo_amp * 0.4 * depth;

    if (++r->write >= r->buf_len) r->write = 0;

    double mix = r->params[BK_ROTARY_MIX];
    return (float)((double)input * (1.0 - mix) + wet * mix);
}

void bk_rotary_process(bk_rotary *r, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_rotary_tick(r, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_rotary_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_rotary_init((bk_rotary *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_rotary_reset((bk_rotary *)u); }
static void  g_set(void *u, int p, float v) { bk_rotary_set_param((bk_rotary *)u, p, v); }
static float g_get(const void *u, int p) { return bk_rotary_get_param((const bk_rotary *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_rotary_process((bk_rotary *)u, in[0], out[0], n);
}

const bk_unit_class bk_rotary_class = {
    .id = "rotary",
    .name = "Rotary Speaker",
    .category = "modulation",
    .description = "Rotary speaker: Doppler pitch wobble and volume tremolo locked "
        "together, from slow chorale swirl to fast shimmer. Made for organ, "
        "electric piano and pads.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_ROTARY_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_rotary),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
