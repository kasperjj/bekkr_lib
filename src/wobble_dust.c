/*
 * bk_wobble_dust — see include/bekkr/wobble_dust.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges (wobble, dust, mix 0..100) map to 0..1.
 * The original drew from the C library rand(); this port uses the shared
 * per-instance generator (dsp_rng.h), reduced to 31 bits and used with
 * the same modulo arithmetic, so the statistics are the same but the
 * exact random sequence differs.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/wobble_dust.h"

#define BUF_LEN_REF 2048   /* samples at 44.1 kHz; longest read is ~882 */
#define BASE_DELAY  0.012  /* s */
#define SWING       0.008  /* s, at full wobble */

static const bk_param_info k_params[BK_WOBBLE_DUST_NUM_PARAMS] = {
    { "wobble", "Wobble", "",
      "Depth of the slow, random pitch warp. Low values are a faint "
      "unsteadiness; high values sound seasick, like a warped record.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "dust", "Dust", "",
      "Crackle: density and loudness of random clicks. Rises steeply, "
      "from the odd pop to a busy surface noise. Crackles even on "
      "silence.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance. Partial mixes against the steady dry signal "
      "also add a chorus-like shimmer.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
};

size_t bk_wobble_dust_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
}

bk_status bk_wobble_dust_init(bk_wobble_dust *w, float sample_rate, void *memory,
                              size_t memory_size) {
    if (!w || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_wobble_dust_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(w, 0, sizeof(*w));
    w->sample_rate = sample_rate;
    w->buf = (float *)memory;
    w->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    w->approach = bk_onepole_tau(0.2, sample_rate);
    w->base_len = BASE_DELAY * w->sample_rate;
    w->swing_len = SWING * w->sample_rate;
    w->click_scale = BK_REF_RATE / w->sample_rate;
    for (int i = 0; i < BK_WOBBLE_DUST_NUM_PARAMS; i++) w->params[i] = k_params[i].def;
    bk_wobble_dust_reset(w);
    return BK_OK;
}

void bk_wobble_dust_reset(bk_wobble_dust *w) {
    memset(w->buf, 0, (size_t)w->buf_len * sizeof(float));
    w->write = 0;
    w->walk = 0.0;
    w->target = 0.0;
    w->countdown = 0;
    w->rng = dsp_rng_seed(w->seed);
}

void bk_wobble_dust_seed(bk_wobble_dust *w, uint32_t seed) {
    w->seed = seed;
    w->rng = dsp_rng_seed(seed);
}

void bk_wobble_dust_set_param(bk_wobble_dust *w, int param, float value) {
    if (param < 0 || param >= BK_WOBBLE_DUST_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == w->params[param]) return;
    w->params[param] = v;
}

float bk_wobble_dust_get_param(const bk_wobble_dust *w, int param) {
    if (param < 0 || param >= BK_WOBBLE_DUST_NUM_PARAMS) return 0.0f;
    return w->params[param];
}

float bk_wobble_dust_tick(bk_wobble_dust *w, float input) {
    w->buf[w->write] = input;

    /* Random walk: a new target every 30..100 ms, approached slowly. */
    if (w->countdown <= 0) {
        w->target = (double)((dsp_rng_31(&w->rng) % 2001) - 1000) / 1000.0;
        int n = 1300 + dsp_rng_31(&w->rng) % 3000;   /* samples at 44.1 kHz */
        w->countdown = (int)((double)n * w->sample_rate / BK_REF_RATE + 0.5);
    }
    w->countdown--;
    w->walk += (w->target - w->walk) * w->approach;

    double depth = w->params[BK_WOBBLE_DUST_WOBBLE];
    double tap = (double)w->write - (w->base_len + w->walk * w->swing_len * depth);
    while (tap < 0.0) tap += (double)w->buf_len;
    double wet = bk_ring_hermite(w->buf, w->buf_len, tap);

    if (++w->write >= w->buf_len) w->write = 0;

    /* Dust: sparse clicks, probability ∝ dust², size ∝ dust. */
    double dust = w->params[BK_WOBBLE_DUST_DUST];
    if (dust > 0.0) {
        double prob = dust * dust * 0.003 * w->click_scale;
        if ((double)(dsp_rng_31(&w->rng) % 100000) / 100000.0 < prob) {
            double click = ((double)(dsp_rng_31(&w->rng) % 2001) - 1000.0) / 1000.0 * dust * 0.5;
            wet += click;
        }
    }

    double mix = w->params[BK_WOBBLE_DUST_MIX];
    return (float)((double)input * (1.0 - mix) + wet * mix);
}

void bk_wobble_dust_process(bk_wobble_dust *w, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_wobble_dust_tick(w, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_wobble_dust_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_wobble_dust_init((bk_wobble_dust *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_wobble_dust_reset((bk_wobble_dust *)u); }
static void  g_set(void *u, int p, float v) { bk_wobble_dust_set_param((bk_wobble_dust *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_wobble_dust_get_param((const bk_wobble_dust *)u, p);
}
static void  g_seed(void *u, uint32_t seed) {
    bk_wobble_dust_seed((bk_wobble_dust *)u, seed);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_wobble_dust_process((bk_wobble_dust *)u, in[0], out[0], n);
}

const bk_unit_class bk_wobble_dust_class = {
    .id = "wobble_dust",
    .name = "Wobble & Dust",
    .category = "modulation",
    .description = "Lo-fi record character: a slow random pitch warp plus optional "
        "vinyl-style crackle.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_WOBBLE_DUST_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_wobble_dust),
    .flags = BK_UNIT_SELF_NOISE,
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
