/*
 * bk_tape_echo — see include/bekkr/tape_echo.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original controls: time was a beat division of
 * the global tempo, here it is seconds (an eighth note at 120 BPM,
 * 0.25 s, is the default); feedback, age and mix are the old 0..100
 * value / 100. The original's delay line held 1 s; here the host picks
 * the maximum.
 *
 * Wow and flutter depths (12 and 3 samples) and the damping coefficient
 * were voiced at 44.1 kHz and are rescaled for other rates.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/tape_echo.h"

#define WOW_HZ      0.7
#define FLUTTER_HZ  6.0
#define WOW_REF     12.0   /* samples at 44.1 kHz */
#define FLUTTER_REF 3.0
#define GUARD       2      /* longest delay is buf_len − GUARD */

static const bk_param_info k_params[BK_TAPE_ECHO_NUM_PARAMS] = {
    { "time", "Time", "s",
      "Delay time. Clamped to the longest delay the provided memory "
      "allows.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 2.0f, 0.25f, 0, NULL },
    { "feedback", "Feedback", "",
      "How much of each repeat comes back. Saturates softly near the top "
      "for tape grit rather than running away.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "age", "Age", "",
      "Condition of the tape: 0 is fresh, clean and bright; 1 is worn, "
      "with audible wow and flutter and repeats that darken each pass.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is echoes only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
};

static void update_derived(bk_tape_echo *e, int param) {
    double sr = e->sample_rate;
    e->base_delay = (double)e->params[BK_TAPE_ECHO_TIME] * sr;
    if (param < 0 || param == BK_TAPE_ECHO_AGE) {
        /* Older tape darkens the loop: tone 1 (bright) .. 0.3 (dark). */
        double tone = 1.0 - (double)e->params[BK_TAPE_ECHO_AGE] * 0.7;
        e->lp_coef = bk_onepole_rescale(0.05 + tone * 0.93, sr);
    }
}

size_t bk_tape_echo_memory_size(float sample_rate, float max_time) {
    if (!(sample_rate > 0.0f) || !(max_time > 0.0f)) return 0;
    size_t n = (size_t)((double)max_time * (double)sample_rate + 0.5) + GUARD + 2;
    return n * sizeof(float);
}

bk_status bk_tape_echo_init(bk_tape_echo *e, float sample_rate, void *memory, size_t memory_size) {
    if (!e || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    size_t len = memory_size / sizeof(float);
    if (len < (size_t)GUARD + 4 || len > 0x7fffffff) return BK_ERR_MEMORY_SIZE;
    memset(e, 0, sizeof(*e));
    e->sample_rate = sample_rate;
    e->buf = (float *)memory;
    e->buf_len = (int)len;
    double k = sample_rate / BK_REF_RATE;
    e->wow_depth = WOW_REF * k;
    e->flutter_depth = FLUTTER_REF * k;
    for (int i = 0; i < BK_TAPE_ECHO_NUM_PARAMS; i++) e->params[i] = k_params[i].def;
    update_derived(e, -1);
    bk_tape_echo_reset(e);
    return BK_OK;
}

void bk_tape_echo_reset(bk_tape_echo *e) {
    memset(e->buf, 0, (size_t)e->buf_len * sizeof(float));
    e->write = 0;
    e->lp = 0.0;
    e->wow_phase = 0.0;
    e->flutter_phase = 0.0;
}

void bk_tape_echo_set_param(bk_tape_echo *e, int param, float value) {
    if (param < 0 || param >= BK_TAPE_ECHO_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == e->params[param]) return;
    e->params[param] = v;
    update_derived(e, param);
}

float bk_tape_echo_get_param(const bk_tape_echo *e, int param) {
    if (param < 0 || param >= BK_TAPE_ECHO_NUM_PARAMS) return 0.0f;
    return e->params[param];
}

float bk_tape_echo_max_time(const bk_tape_echo *e) {
    return (float)((double)(e->buf_len - GUARD) / e->sample_rate);
}

float bk_tape_echo_tick(bk_tape_echo *e, float input) {
    const int len = e->buf_len;

    /* Wow and flutter move the read tap; depth scales with age. */
    double age = e->params[BK_TAPE_ECHO_AGE];
    double wow = sin(BK_TWO_PI * e->wow_phase);
    double flutter = sin(BK_TWO_PI * e->flutter_phase);
    double mod = age * (wow * e->wow_depth + flutter * e->flutter_depth);

    double delay = e->base_delay + mod;
    if (delay < 1.0) delay = 1.0;
    if (delay >= (double)(len - GUARD)) delay = (double)(len - GUARD);

    double rpos = (double)e->write - delay;
    while (rpos < 0.0) rpos += (double)len;
    double delayed = bk_ring_hermite(e->buf, len, rpos);

    e->lp += e->lp_coef * (delayed - e->lp);

    /* Soft saturation in the loop for tape grit. */
    double fbk = (double)e->params[BK_TAPE_ECHO_FEEDBACK] * 0.95;
    double fb = tanh(e->lp * fbk * 1.2) / 1.2;

    e->buf[e->write] = (float)((double)input + fb);
    if (++e->write >= len) e->write = 0;

    /* The transport always wobbles; age only sets how much is heard. */
    e->wow_phase += WOW_HZ / e->sample_rate;
    if (e->wow_phase >= 1.0) e->wow_phase -= 1.0;
    e->flutter_phase += FLUTTER_HZ / e->sample_rate;
    if (e->flutter_phase >= 1.0) e->flutter_phase -= 1.0;

    double mix = e->params[BK_TAPE_ECHO_MIX];
    return (float)((double)input * (1.0 - mix) + e->lp * mix);
}

void bk_tape_echo_process(bk_tape_echo *e, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_tape_echo_tick(e, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) {
    (void)cls;
    return bk_tape_echo_memory_size(sr, BK_TAPE_ECHO_GENERIC_MAX_TIME);
}
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_tape_echo_init((bk_tape_echo *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_tape_echo_reset((bk_tape_echo *)u); }
static void  g_set(void *u, int p, float v) { bk_tape_echo_set_param((bk_tape_echo *)u, p, v); }
static float g_get(const void *u, int p) { return bk_tape_echo_get_param((const bk_tape_echo *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_tape_echo_process((bk_tape_echo *)u, in[0], out[0], n);
}

const bk_unit_class bk_tape_echo_class = {
    .id = "tape_echo",
    .name = "Tape Echo",
    .category = "delay",
    .description = "Echo with tape-transport character: wow and flutter on the repeats and "
        "one age control from fresh and bright to worn, drifting and dark.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_TAPE_ECHO_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_tape_echo),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
