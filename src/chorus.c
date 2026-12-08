/*
 * bk_chorus — see include/bekkr/chorus.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: rate 0..100 → 0.1·50^(rate/100) Hz,
 * depth 0..100 → 0..15 ms of delay swing. Both are now set directly.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/chorus.h"

#define BUF_LEN_REF 2048   /* samples at 44.1 kHz; longest read is ~1015 */
#define BASE_DELAY  0.008  /* s */

static const bk_param_info k_params[BK_CHORUS_NUM_PARAMS] = {
    { "rate", "Rate", "Hz",
      "Speed of the movement: slow shimmer at the bottom, watery wobble "
      "at the top.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.1f, 5.0f, 0.3234f, 0, NULL },
    { "depth", "Depth", "s",
      "How far the delay swings, which sets how much the copies detune. "
      "A few milliseconds is subtle widening; 15 ms is seasick.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 0.015f, 0.0075f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is the detuned copies only. "
      "0.5 gives the classic chorus.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_chorus *c) {
    c->phase_inc = (double)c->params[BK_CHORUS_RATE] / c->sample_rate;
    c->depth_len = (double)c->params[BK_CHORUS_DEPTH] * c->sample_rate;
}

size_t bk_chorus_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return 2 * bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

bk_status bk_chorus_init(bk_chorus *c, float sample_rate, void *memory, size_t memory_size) {
    if (!c || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_chorus_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    c->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    bk_arena arena = { (unsigned char *)memory, memory_size };
    c->buf_l = (float *)bk_arena_take(&arena, (size_t)c->buf_len * sizeof(float));
    c->buf_r = (float *)bk_arena_take(&arena, (size_t)c->buf_len * sizeof(float));
    c->base_len = BASE_DELAY * c->sample_rate;
    for (int i = 0; i < BK_CHORUS_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c);
    bk_chorus_reset(c);
    return BK_OK;
}

void bk_chorus_reset(bk_chorus *c) {
    memset(c->buf_l, 0, (size_t)c->buf_len * sizeof(float));
    memset(c->buf_r, 0, (size_t)c->buf_len * sizeof(float));
    c->write = 0;
    c->phase = 0.0;
}

void bk_chorus_set_param(bk_chorus *c, int param, float value) {
    if (param < 0 || param >= BK_CHORUS_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c);
}

float bk_chorus_get_param(const bk_chorus *c, int param) {
    if (param < 0 || param >= BK_CHORUS_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

void bk_chorus_tick(bk_chorus *c, float *l, float *r) {
    c->buf_l[c->write] = *l;
    c->buf_r[c->write] = *r;

    /* Right LFO a quarter cycle ahead of the left, for width. */
    double phases[2] = { c->phase, c->phase + 0.25 };
    if (phases[1] >= 1.0) phases[1] -= 1.0;
    const float *bufs[2] = { c->buf_l, c->buf_r };
    double wet[2];

    for (int ch = 0; ch < 2; ch++) {
        double sum = 0.0;
        /* Two taps half a cycle apart: one always detuned up while the
         * other is detuned down. */
        for (int t = 0; t < 2; t++) {
            double ph = phases[ch] + (t ? 0.5 : 0.0);
            if (ph >= 1.0) ph -= 1.0;
            double lfo = 0.5 + 0.5 * sin(BK_TWO_PI * ph);   /* 0 .. 1 */
            double dly = c->base_len + c->depth_len * lfo;
            double tap = (double)c->write - dly;
            while (tap < 0.0) tap += (double)c->buf_len;
            sum += bk_ring_hermite(bufs[ch], c->buf_len, tap);
        }
        wet[ch] = sum * 0.7071067811865476;  /* two decorrelated taps ≈ +3 dB */
    }

    if (++c->write >= c->buf_len) c->write = 0;
    c->phase += c->phase_inc;
    if (c->phase >= 1.0) c->phase -= 1.0;

    double mix = c->params[BK_CHORUS_MIX];
    *l = (float)((double)*l * (1.0 - mix) + wet[0] * mix);
    *r = (float)((double)*r * (1.0 - mix) + wet[1] * mix);
}

void bk_chorus_process(bk_chorus *c, const float *in_l, const float *in_r,
                       float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_chorus_tick(c, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_chorus_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_chorus_init((bk_chorus *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_chorus_reset((bk_chorus *)u); }
static void  g_set(void *u, int p, float v) { bk_chorus_set_param((bk_chorus *)u, p, v); }
static float g_get(const void *u, int p) { return bk_chorus_get_param((const bk_chorus *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_chorus_process((bk_chorus *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_chorus_class = {
    .id = "chorus",
    .name = "Chorus",
    .category = "modulation",
    .description = "Stereo chorus: each side doubled against two copies detuned in "
        "opposite directions, left and right offset for width. Subtle settings add "
        "width and sheen, deep ones obvious watery movement.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_CHORUS_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_chorus),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
