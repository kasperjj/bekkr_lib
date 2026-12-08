/*
 * bk_reverse — see include/bekkr/reverse.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (p = value / 100):
 *   time     = 0.1 + 1.9 · p² seconds (the old squared mapping; the old
 *              default 50 is 0.575 s). Chunk length is truncated to
 *              whole samples.
 *   feedback, tone, mix = p.
 * The tone lowpass coefficient (1 − 0.95 · tone) was voiced at 44.1 kHz
 * and is rescaled for other rates.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/reverse.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */
#define FADE_REF    441.0     /* 10 ms */

static const bk_param_info k_params[BK_REVERSE_NUM_PARAMS] = {
    { "time", "Time", "s",
      "Length of each reversed chunk: short values give choppy, "
      "syllable-sized reversals, long ones whole phrases played backwards.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.1f, 2.0f, 0.575f, 0, NULL },
    { "feedback", "Feedback", "",
      "How much of the reversed signal is recorded again, stacking layers "
      "of reversal (reversed-reversed comes back forwards).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "tone", "Tone", "",
      "Darkens the reversed signal: 0 is untouched, 1 is a heavy "
      "roll-off for a warm, worn-tape colour.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is reversed only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_reverse *r, int param) {
    const int all = param < 0;
    double sr = r->sample_rate;
    if (all || param == BK_REVERSE_TIME) {
        int chunk = (int)((double)r->params[BK_REVERSE_TIME] * sr);
        if (chunk < 256) chunk = 256;
        if (chunk > r->buf_len) chunk = r->buf_len;
        r->chunk_target = chunk;
    }
    if (all || param == BK_REVERSE_TONE)
        r->lp_coef = bk_onepole_rescale(1.0 - (double)r->params[BK_REVERSE_TONE] * 0.95, sr);
}

size_t bk_reverse_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_reverse_init(bk_reverse *r, float sample_rate, void *memory, size_t memory_size) {
    if (!r || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_reverse_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(r, 0, sizeof(*r));
    r->sample_rate = sample_rate;
    r->buf = (float *)memory;
    r->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    r->fade_len = bk_scale_len(FADE_REF, sample_rate);
    for (int i = 0; i < BK_REVERSE_NUM_PARAMS; i++) r->params[i] = k_params[i].def;
    update_derived(r, -1);
    bk_reverse_reset(r);
    return BK_OK;
}

void bk_reverse_reset(bk_reverse *r) {
    memset(r->buf, 0, (size_t)r->buf_len * sizeof(float));
    r->write = 0;
    r->read_pos = 0.0;
    r->chunk_left = 0;
    r->chunk_len = 0;
    r->lp = 0.0;
    r->fb = 0.0;
}

void bk_reverse_set_param(bk_reverse *r, int param, float value) {
    if (param < 0 || param >= BK_REVERSE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == r->params[param]) return;
    r->params[param] = v;
    update_derived(r, param);
}

float bk_reverse_get_param(const bk_reverse *r, int param) {
    if (param < 0 || param >= BK_REVERSE_NUM_PARAMS) return 0.0f;
    return r->params[param];
}

float bk_reverse_tick(bk_reverse *r, float input) {
    const int len = r->buf_len;

    /* Record input + feedback, hard-limited to ±1. */
    double in_d = (double)input + (double)r->params[BK_REVERSE_FEEDBACK] * r->fb;
    if (in_d > 1.0) in_d = 1.0;
    if (in_d < -1.0) in_d = -1.0;
    r->buf[r->write] = (float)in_d;
    if (++r->write >= len) r->write = 0;

    /* When a chunk ends, start the next one at the newest sample and walk
     * backwards: the last chunk-length of audio, reversed. */
    if (r->chunk_left <= 0) {
        r->chunk_len = r->chunk_target;
        r->chunk_left = r->chunk_target;
        r->read_pos = (double)((r->write - 1 + len) % len);
    }

    int rp = (int)r->read_pos;
    if (rp < 0) rp = 0;
    if (rp >= len) rp = len - 1;
    double reversed = (double)r->buf[rp];

    /* Linear fades at both chunk edges mask the splice. */
    int fade_len = r->fade_len;
    if (fade_len > r->chunk_len / 4) fade_len = r->chunk_len / 4;
    int into = r->chunk_len - r->chunk_left;
    double fade = 1.0;
    if (fade_len > 0) {
        if (into < fade_len)
            fade = (double)into / (double)fade_len;
        else if (r->chunk_left < fade_len)
            fade = (double)r->chunk_left / (double)fade_len;
    }
    reversed *= fade;

    r->lp += r->lp_coef * (reversed - r->lp);
    double toned = r->lp;
    r->fb = toned;

    r->read_pos -= 1.0;
    while (r->read_pos < 0.0) r->read_pos += (double)len;
    r->chunk_left--;

    double mix = r->params[BK_REVERSE_MIX];
    return (float)((double)input * (1.0 - mix) + toned * mix);
}

void bk_reverse_process(bk_reverse *r, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_reverse_tick(r, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_reverse_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_reverse_init((bk_reverse *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_reverse_reset((bk_reverse *)u); }
static void  g_set(void *u, int p, float v) { bk_reverse_set_param((bk_reverse *)u, p, v); }
static float g_get(const void *u, int p) { return bk_reverse_get_param((const bk_reverse *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_reverse_process((bk_reverse *)u, in[0], out[0], n);
}

const bk_unit_class bk_reverse_class = {
    .id = "reverse",
    .name = "Reverse Delay",
    .category = "delay",
    .description = "Reverse delay: plays the input back in reversed chunks, with feedback "
        "for stacked reversals and a tone control for a warm, worn-tape colour.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_REVERSE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_reverse),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
