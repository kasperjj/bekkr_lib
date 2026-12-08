/*
 * bk_granular_scrub — see include/bekkr/granular_scrub.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (p = value / 100):
 *   position = p.
 *   size     = 220 · 40^p samples at 44.1 kHz (5 .. 200 ms) → seconds;
 *              the default 0.02182 s is the old default 40 (962 samples).
 *   density  = 2 · 100^p Hz (the old spawn period 0.5 s · 0.01^p); the
 *              old default 50 is 20 Hz.
 *   scatter, mix = p; freeze unchanged.
 * Grain length and spawn period are truncated to whole samples as in the
 * original (with a 1e-4 sample allowance for float rounding of the
 * params, which reproduces every original 0..100 setting exactly).
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/granular_scrub.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */

static const bk_param_info k_params[BK_GRANULAR_SCRUB_NUM_PARAMS] = {
    { "position", "Position", "",
      "Centre of the grain cloud in the recorded two seconds: 0 is the "
      "oldest audio, 1 the newest. Sweep it for time-stretchy drift.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "size", "Size", "s",
      "Length of each grain: a few milliseconds for buzzy, pitched "
      "granular tones, up to 200 ms for recognisable fragments.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.005f, 0.2f, 0.02182f, 0, NULL },
    { "density", "Density", "Hz",
      "Grains per second: low values give sparse blips, high values a "
      "thick overlapping cloud.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 2.0f, 200.0f, 20.0f, 0, NULL },
    { "scatter", "Scatter", "",
      "Random spread of grain start points around the position: 0 is "
      "pinpoint, 1 anywhere in the buffer.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "freeze", "Freeze", "",
      "Stop recording so the captured audio holds still while you scrub.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is grains only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_granular_scrub *s) {
    double sr = s->sample_rate;
    int len = (int)((double)s->params[BK_GRANULAR_SCRUB_SIZE] * sr + 1e-4);
    if (len < 50) len = 50;
    if (len > s->buf_len / 2) len = s->buf_len / 2;
    s->grain_len = len;

    int period = (int)(sr / (double)s->params[BK_GRANULAR_SCRUB_DENSITY] + 1e-4);
    if (period < 10) period = 10;
    s->spawn_period = period;

    /* At full scatter a grain may start half a buffer either side, so the
     * cloud covers everything captured. */
    s->scatter_max = (double)s->params[BK_GRANULAR_SCRUB_SCATTER] * (double)(s->buf_len / 2);
    s->overlap = (double)len / (double)period;
}

size_t bk_granular_scrub_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_granular_scrub_init(bk_granular_scrub *s, float sample_rate, void *memory,
                                 size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_granular_scrub_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->buf = (float *)memory;
    s->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_GRANULAR_SCRUB_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s);
    /* A fresh instance always starts with a clean buffer. */
    memset(s->buf, 0, (size_t)s->buf_len * sizeof(float));
    bk_granular_scrub_reset(s);
    return BK_OK;
}

void bk_granular_scrub_reset(bk_granular_scrub *s) {
    /* Keep the captured audio while frozen: that is the point of freeze. */
    if (s->params[BK_GRANULAR_SCRUB_FREEZE] < 0.5f) {
        memset(s->buf, 0, (size_t)s->buf_len * sizeof(float));
        s->write = 0;
    }
    memset(s->grains, 0, sizeof(s->grains));
    s->clock = 0;
    s->rng = dsp_rng_seed(s->seed);
}

void bk_granular_scrub_seed(bk_granular_scrub *s, uint32_t seed) {
    s->seed = seed;
    s->rng = dsp_rng_seed(seed);
}

void bk_granular_scrub_set_param(bk_granular_scrub *s, int param, float value) {
    if (param < 0 || param >= BK_GRANULAR_SCRUB_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s);
}

float bk_granular_scrub_get_param(const bk_granular_scrub *s, int param) {
    if (param < 0 || param >= BK_GRANULAR_SCRUB_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

float bk_granular_scrub_tick(bk_granular_scrub *s, float input) {
    const int len = s->buf_len;
    const double dlen = (double)len;

    if (s->params[BK_GRANULAR_SCRUB_FREEZE] < 0.5f) {
        s->buf[s->write] = input;
        if (++s->write >= len) s->write = 0;
    }

    /* Position is chronological: the write head is the oldest sample. */
    double pos_chrono = (double)s->params[BK_GRANULAR_SCRUB_POSITION] * dlen;
    double center = (double)s->write + pos_chrono;
    while (center >= dlen) center -= dlen;

    if (s->clock <= 0) {
        for (int g = 0; g < BK_GRANULAR_NUM_GRAINS; g++) {
            bk_granular_grain *gr = &s->grains[g];
            if (gr->active) continue;
            double r = dsp_rng_unit(&s->rng) - 0.5;
            double start = center + r * 2.0 * s->scatter_max;
            while (start < 0.0) start += dlen;
            while (start >= dlen) start -= dlen;
            gr->active = 1;
            gr->pos = start;
            gr->phase = 0.0;
            gr->length = s->grain_len;
            gr->pitch = 1.0;
            gr->amp = 1.0;
            break;
        }
        s->clock = s->spawn_period;
    } else {
        s->clock--;
    }

    double wet = 0.0;
    for (int g = 0; g < BK_GRANULAR_NUM_GRAINS; g++) {
        bk_granular_grain *gr = &s->grains[g];
        if (!gr->active) continue;
        double window = 0.5 * (1.0 - cos(gr->phase * BK_TWO_PI));
        double rp = gr->pos;
        while (rp < 0.0) rp += dlen;
        while (rp >= dlen) rp -= dlen;
        wet += bk_ring_hermite(s->buf, len, rp) * window;

        gr->pos += gr->pitch;
        while (gr->pos >= dlen) gr->pos -= dlen;
        if (gr->length > 0)
            gr->phase += 1.0 / (double)gr->length;
        else
            gr->phase = 1.0;
        if (gr->phase >= 1.0) gr->active = 0;
    }

    /* Keep the level steady as the cloud thickens. */
    if (s->overlap > 1.0) wet /= sqrt(s->overlap);

    double mix = s->params[BK_GRANULAR_SCRUB_MIX];
    return (float)((1.0 - mix) * (double)input + mix * wet);
}

void bk_granular_scrub_process(bk_granular_scrub *s, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_granular_scrub_tick(s, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_granular_scrub_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_granular_scrub_init((bk_granular_scrub *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_granular_scrub_reset((bk_granular_scrub *)u); }
static void  g_set(void *u, int p, float v) {
    bk_granular_scrub_set_param((bk_granular_scrub *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_granular_scrub_get_param((const bk_granular_scrub *)u, p);
}
static void  g_seed(void *u, uint32_t seed) {
    bk_granular_scrub_seed((bk_granular_scrub *)u, seed);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_granular_scrub_process((bk_granular_scrub *)u, in[0], out[0], n);
}

const bk_unit_class bk_granular_scrub_class = {
    .id = "granular_scrub",
    .name = "Granular Scrub",
    .category = "granular",
    .description = "A grain cloud you steer through the last two seconds of input: "
        "position, grain size, density and scatter, with freeze to hold the "
        "recording still while you scrub.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_GRANULAR_SCRUB_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_granular_scrub),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
