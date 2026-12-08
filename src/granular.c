/*
 * bk_granular — see include/bekkr/granular.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls: texture, jitter,
 * feedback and mix are the old value / 100. The original pitch control
 * counted scale degrees of the current key's mode (±14 degrees = ±2
 * octaves); here it is plain semitones (±24). Time was a beat division
 * of the global tempo; here it is seconds (an eighth note at 120 BPM,
 * 0.25 s, is the default).
 */
#include <string.h>

#include "granular_common.h"
#include "dsp_rng.h"
#include "bekkr/granular.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */

static const bk_param_info k_params[BK_GRANULAR_NUM_PARAMS] = {
    { "time", "Time", "s",
      "How far behind the input the grains read: the echo time of the "
      "granular delay.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 2.0f, 0.25f, 0, NULL },
    { "texture", "Texture", "",
      "Grain density and length together: 0 is sparse, long grains "
      "(about 1 per second, 200 ms each) for a broken-up echo; 1 is "
      "dense, short grains (30 per second, 30 ms each) for a shimmering "
      "cloud.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "pitch", "Pitch", "st",
      "Transposition of the grains in semitones. +12 with feedback gives "
      "a shimmer that climbs in octaves.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "jitter", "Jitter", "",
      "Random scatter of each grain's read position (up to half the "
      "delay time) and pitch (up to ±7 semitones). 0 is a clean, "
      "regular grain stream.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "feedback", "Feedback", "",
      "How much of the grain cloud is written back into the buffer, "
      "through a soft saturator, for evolving, smeared textures.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is grains only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_granular *g, int param) {
    const int all = param < 0;
    double sr = g->sample_rate;
    if (all || param == BK_GRANULAR_PITCH)
        g->base_ratio = pow(2.0, (double)g->params[BK_GRANULAR_PITCH] / 12.0);

    if (all || param == BK_GRANULAR_TIME) {
        int delay = (int)((double)g->params[BK_GRANULAR_TIME] * sr);
        if (delay < 1) delay = 1;
        if (delay >= g->buf_len) delay = g->buf_len - 1;
        g->delay_samples = delay;
    }

    if (all || param == BK_GRANULAR_TEXTURE) {
        /* Texture: density 1..30 Hz (exp), grain length 200..30 ms (exp). */
        double tex = (double)g->params[BK_GRANULAR_TEXTURE];
        double density_hz = 1.0 * pow(30.0, tex);
        double grain_len_ms = 200.0 * pow(30.0 / 200.0, tex);
        int len = (int)(grain_len_ms * 0.001 * sr);
        if (len < 32) len = 32;
        g->grain_len = len;
        int spawn = (int)(sr / density_hz);
        if (spawn < 1) spawn = 1;
        g->spawn_interval = spawn;
        /* Hann grains sum to about density · length / 2. */
        g->overlap = density_hz * (double)len / sr;
    }
}

size_t bk_granular_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_granular_init(bk_granular *g, float sample_rate, void *memory, size_t memory_size) {
    if (!g || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_granular_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    g->buf = (float *)memory;
    g->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_GRANULAR_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    update_derived(g, -1);
    bk_granular_reset(g);
    return BK_OK;
}

void bk_granular_reset(bk_granular *g) {
    memset(g->buf, 0, (size_t)g->buf_len * sizeof(float));
    memset(g->grains, 0, sizeof(g->grains));
    g->write = 0;
    g->clock = 0;
    g->rng = dsp_rng_seed(g->seed);
}

void bk_granular_seed(bk_granular *g, uint32_t seed) {
    g->seed = seed;
    g->rng = dsp_rng_seed(seed);
}

void bk_granular_set_param(bk_granular *g, int param, float value) {
    if (param < 0 || param >= BK_GRANULAR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == g->params[param]) return;
    g->params[param] = v;
    update_derived(g, param);
}

float bk_granular_get_param(const bk_granular *g, int param) {
    if (param < 0 || param >= BK_GRANULAR_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

float bk_granular_tick(bk_granular *g, float input) {
    const int len = g->buf_len;
    double jit = (double)g->params[BK_GRANULAR_JITTER];

    if (g->clock <= 0) {
        g->clock = g->spawn_interval;
        for (int i = 0; i < BK_GRANULAR_NUM_GRAINS; i++) {
            bk_granular_grain *gr = &g->grains[i];
            if (gr->active) continue;
            gr->active = 1;
            gr->phase = 0.0;
            gr->length = g->grain_len;

            double pos_jit = (((double)(dsp_rng_31(&g->rng) % 2001) - 1000.0) / 1000.0)
                             * jit * (double)g->delay_samples * 0.5;
            int read_offset = g->delay_samples + (int)pos_jit;
            if (read_offset < 1) read_offset = 1;
            if (read_offset >= len) read_offset = len - 1;
            int start = g->write - read_offset;
            while (start < 0) start += len;
            gr->pos = (double)start;

            double pitch_jit = (((double)(dsp_rng_31(&g->rng) % 2001) - 1000.0) / 1000.0)
                               * jit * 7.0;
            gr->pitch = g->base_ratio * pow(2.0, pitch_jit / 12.0);
            gr->amp = 0.7 + ((double)(dsp_rng_31(&g->rng) % 1000) / 1000.0) * 0.3;
            break;
        }
    }
    g->clock--;

    double wet = bk_grains_sum(g->grains, BK_GRANULAR_NUM_GRAINS, g->buf, len, NULL);
    if (g->overlap > 0.5) wet /= sqrt(g->overlap * 2.0);

    double fbk = (double)g->params[BK_GRANULAR_FEEDBACK] * 0.92;
    g->buf[g->write] = (float)tanh((double)input + wet * fbk);
    if (++g->write >= len) g->write = 0;

    double mix = g->params[BK_GRANULAR_MIX];
    return (float)((double)input * (1.0 - mix) + wet * mix);
}

void bk_granular_process(bk_granular *g, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_granular_tick(g, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_granular_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_granular_init((bk_granular *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_granular_reset((bk_granular *)u); }
static void  g_set(void *u, int p, float v) { bk_granular_set_param((bk_granular *)u, p, v); }
static float g_get(const void *u, int p) { return bk_granular_get_param((const bk_granular *)u, p); }
static void  g_seed(void *u, uint32_t seed) { bk_granular_seed((bk_granular *)u, seed); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_granular_process((bk_granular *)u, in[0], out[0], n);
}

const bk_unit_class bk_granular_class = {
    .id = "granular",
    .name = "Granular Delay",
    .category = "granular",
    .description = "Granular delay: a stream of short grains read from behind the input, "
        "from a broken-up echo to a dense shimmering cloud, with pitch, jitter and "
        "saturating feedback.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_GRANULAR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_granular),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
