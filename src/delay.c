/*
 * bk_delay — see include/bekkr/delay.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/delay.h"

/* Guard samples so the Hermite read never touches the write head. */
#define GUARD 4

static const bk_param_info k_params[BK_DELAY_NUM_PARAMS] = {
    { "time", "Time", "s",
      "Delay time. Changes glide like tape instead of clicking. Clamped "
      "to the longest delay the provided memory allows.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 4.0f, 0.25f, 0, NULL },
    { "feedback", "Feedback", "",
      "How much of each repeat comes back. Saturates softly near the top "
      "rather than running away.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
    { "tone", "Tone", "Hz",
      "Lowpass cutoff inside the feedback loop: each repeat gets this much "
      "darker. Low values give dub-style murky echoes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 300.0f, 20000.0f, 6500.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is echoes only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
};

static void update_derived(bk_delay *d, int param) {
    const int all = param < 0;
    if (all || param == BK_DELAY_TIME) {
        double len = (double)d->params[BK_DELAY_TIME] * d->sample_rate;
        double max_len = (double)(d->buf_len - GUARD);
        if (len > max_len) len = max_len;
        if (len < 1.0) len = 1.0;
        d->target_len = len;
    }
    /* Capped below 1 so the loop can't run away. */
    d->feedback = (double)d->params[BK_DELAY_FEEDBACK] * 0.95;
    if (all || param == BK_DELAY_TONE) {
        double nyq_guard = 0.49 * d->sample_rate;
        double tone = d->params[BK_DELAY_TONE];
        if (tone > nyq_guard) tone = nyq_guard;
        d->tone_coef = bk_onepole_hz(tone, d->sample_rate);
    }
}

size_t bk_delay_memory_size(float sample_rate, float max_time) {
    if (!(sample_rate > 0.0f) || !(max_time > 0.0f)) return 0;
    size_t n = (size_t)((double)max_time * (double)sample_rate + 0.5) + GUARD + 1;
    return n * sizeof(float);
}

bk_status bk_delay_init(bk_delay *d, float sample_rate, void *memory, size_t memory_size) {
    if (!d || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    size_t len = memory_size / sizeof(float);
    if (len < (size_t)GUARD + 2 || len > 0x7fffffff) return BK_ERR_MEMORY_SIZE;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    d->buf = (float *)memory;
    d->buf_len = (int)len;
    d->time_coef = bk_onepole_tau(0.05, sample_rate);
    for (int i = 0; i < BK_DELAY_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d, -1);
    bk_delay_reset(d);
    return BK_OK;
}

void bk_delay_reset(bk_delay *d) {
    memset(d->buf, 0, (size_t)d->buf_len * sizeof(float));
    d->write = 0;
    d->cur_len = 0.0;
    d->lp = 0.0;
}

void bk_delay_set_param(bk_delay *d, int param, float value) {
    if (param < 0 || param >= BK_DELAY_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    update_derived(d, param);
}

float bk_delay_get_param(const bk_delay *d, int param) {
    if (param < 0 || param >= BK_DELAY_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

float bk_delay_max_time(const bk_delay *d) {
    return (float)((double)(d->buf_len - GUARD) / d->sample_rate);
}

float bk_delay_tick(bk_delay *d, float input) {
    /* Glide the delay time; the first sample after reset snaps. */
    if (d->cur_len < 1.0) d->cur_len = d->target_len;
    d->cur_len += d->time_coef * (d->target_len - d->cur_len);

    double rpos = (double)d->write - d->cur_len;
    while (rpos < 0.0) rpos += (double)d->buf_len;
    double delayed = bk_ring_hermite(d->buf, d->buf_len, rpos);

    d->lp += d->tone_coef * (delayed - d->lp);

    /* Soft saturation in the loop: grit at high feedback, no runaway. */
    double fb = tanh(d->lp * d->feedback * 1.2) / 1.2;

    d->buf[d->write] = (float)((double)input + fb);
    if (++d->write >= d->buf_len) d->write = 0;

    double mix = d->params[BK_DELAY_MIX];
    return (float)((double)input * (1.0 - mix) + d->lp * mix);
}

void bk_delay_process(bk_delay *d, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_delay_tick(d, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) {
    (void)cls;
    return bk_delay_memory_size(sr, BK_DELAY_GENERIC_MAX_TIME);
}
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_delay_init((bk_delay *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_delay_reset((bk_delay *)u); }
static void  g_set(void *u, int p, float v) { bk_delay_set_param((bk_delay *)u, p, v); }
static float g_get(const void *u, int p) { return bk_delay_get_param((const bk_delay *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_delay_process((bk_delay *)u, in[0], out[0], n);
}

const bk_unit_class bk_delay_class = {
    .id = "delay",
    .name = "Delay",
    .category = "delay",
    .description = "Feedback delay with character: each repeat darkens and picks up soft "
        "saturation, and time changes glide like tape instead of clicking.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_DELAY_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_delay),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
