/*
 * bk_granular_blur — see include/bekkr/granular_blur.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls: amount, smear,
 * feedback and mix are the old value / 100. The original pitch counted
 * scale degrees of the current key's mode (±14 = ±2 octaves); here it
 * is plain semitones (±24).
 */
#include <string.h>

#include "granular_common.h"
#include "dsp_rng.h"
#include "bekkr/granular_blur.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */

static const bk_param_info k_params[BK_GRANULAR_BLUR_NUM_PARAMS] = {
    { "amount", "Amount", "",
      "Grain size and density together: 0 is short (30 ms), sparse "
      "grains for a light blur; 1 is long (250 ms), heavily overlapping "
      "grains for a thick haze.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "smear", "Smear", "",
      "Random scatter of each grain's start (up to 1.5 grain lengths "
      "further back) and pitch (up to ±7 semitones).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
    { "pitch", "Pitch", "st",
      "Transposition of the grains in semitones.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "feedback", "Feedback", "",
      "How much of the blur is written back into the buffer, through a "
      "soft saturator. High values smear into a self-sustaining wash.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.2f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is blur only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
};

static void update_derived(bk_granular_blur *b, int param) {
    const int all = param < 0;
    double sr = b->sample_rate;
    if (all || param == BK_GRANULAR_BLUR_PITCH)
        b->base_ratio = pow(2.0, (double)b->params[BK_GRANULAR_BLUR_PITCH] / 12.0);
    if (param == BK_GRANULAR_BLUR_PITCH) return;

    /* amount → grain size (30..250 ms) and density (2..8 concurrent). */
    double amt = (double)b->params[BK_GRANULAR_BLUR_AMOUNT];
    double size_ms = 30.0 + 220.0 * amt;
    int size = (int)(size_ms * 0.001 * sr);
    if (size < 64) size = 64;
    if (size >= b->buf_len / 2) size = b->buf_len / 2;
    b->size_samples = size;
    b->density = 2.0 + 6.0 * amt;
    int spawn = (int)((double)size / b->density);
    if (spawn < 16) spawn = 16;
    b->spawn_interval = spawn;

    /* smear → position jitter (up to 1.5× grain size) + pitch jitter (±7 st). */
    double smear = (double)b->params[BK_GRANULAR_BLUR_SMEAR];
    int jit = (int)(smear * (double)size * 1.5);
    if (jit < 1) jit = 1;
    b->max_pos_jit = jit;
    b->max_pitch_jit = smear * 7.0;
}

size_t bk_granular_blur_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_granular_blur_init(bk_granular_blur *b, float sample_rate, void *memory,
                                size_t memory_size) {
    if (!b || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_granular_blur_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(b, 0, sizeof(*b));
    b->sample_rate = sample_rate;
    b->buf = (float *)memory;
    b->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_GRANULAR_BLUR_NUM_PARAMS; i++) b->params[i] = k_params[i].def;
    update_derived(b, -1);
    bk_granular_blur_reset(b);
    return BK_OK;
}

void bk_granular_blur_reset(bk_granular_blur *b) {
    memset(b->buf, 0, (size_t)b->buf_len * sizeof(float));
    memset(b->grains, 0, sizeof(b->grains));
    b->write = 0;
    b->clock = 0;
    b->rng = dsp_rng_seed(b->seed);
}

void bk_granular_blur_seed(bk_granular_blur *b, uint32_t seed) {
    b->seed = seed;
    b->rng = dsp_rng_seed(seed);
}

void bk_granular_blur_set_param(bk_granular_blur *b, int param, float value) {
    if (param < 0 || param >= BK_GRANULAR_BLUR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == b->params[param]) return;
    b->params[param] = v;
    update_derived(b, param);
}

float bk_granular_blur_get_param(const bk_granular_blur *b, int param) {
    if (param < 0 || param >= BK_GRANULAR_BLUR_NUM_PARAMS) return 0.0f;
    return b->params[param];
}

float bk_granular_blur_tick(bk_granular_blur *b, float input) {
    const int len = b->buf_len;

    if (b->clock <= 0) {
        b->clock = b->spawn_interval;
        for (int i = 0; i < BK_GRANULAR_NUM_GRAINS; i++) {
            bk_granular_grain *gr = &b->grains[i];
            if (gr->active) continue;
            gr->active = 1;
            gr->phase = 0.0;
            gr->length = b->size_samples;

            /* Read at least one grain length back so reads stay behind
             * the write head even at high pitch ratios. */
            int pos_offset = b->size_samples + (dsp_rng_31(&b->rng) % b->max_pos_jit);
            int start = b->write - pos_offset;
            while (start < 0) start += len;
            gr->pos = (double)start;

            double pitch_jit = (((double)(dsp_rng_31(&b->rng) % 2001) - 1000.0) / 1000.0)
                               * b->max_pitch_jit;
            gr->pitch = b->base_ratio * pow(2.0, pitch_jit / 12.0);
            gr->amp = 0.7 + ((double)(dsp_rng_31(&b->rng) % 1000) / 1000.0) * 0.3;
            break;
        }
    }
    b->clock--;

    double wet = bk_grains_sum(b->grains, BK_GRANULAR_NUM_GRAINS, b->buf, len, NULL);
    /* Compensate for overlap so the level tracks the input. */
    if (b->density > 1.0) wet /= sqrt(b->density);

    /* Feedback is capped lower than the granular delay's: a continuous
     * rewrite blows up easily. */
    double fbk = (double)b->params[BK_GRANULAR_BLUR_FEEDBACK] * 0.85;
    b->buf[b->write] = (float)tanh((double)input + wet * fbk);
    if (++b->write >= len) b->write = 0;

    double mix = b->params[BK_GRANULAR_BLUR_MIX];
    return (float)((double)input * (1.0 - mix) + wet * mix);
}

void bk_granular_blur_process(bk_granular_blur *b, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_granular_blur_tick(b, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_granular_blur_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_granular_blur_init((bk_granular_blur *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_granular_blur_reset((bk_granular_blur *)u); }
static void  g_set(void *u, int p, float v) { bk_granular_blur_set_param((bk_granular_blur *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_granular_blur_get_param((const bk_granular_blur *)u, p);
}
static void  g_seed(void *u, uint32_t seed) {
    bk_granular_blur_seed((bk_granular_blur *)u, seed);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_granular_blur_process((bk_granular_blur *)u, in[0], out[0], n);
}

const bk_unit_class bk_granular_blur_class = {
    .id = "granular_blur",
    .name = "Granular Blur",
    .category = "granular",
    .description = "Continuous granular smear: overlapping grains from just behind the "
        "input blur transients and notes into a soft, moving haze.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_GRANULAR_BLUR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_granular_blur),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
