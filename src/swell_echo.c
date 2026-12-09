/*
 * bk_swell_echo — see include/bekkr/swell_echo.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls (default in brackets):
 *   time       100·20^(p/100) ms, truncated to whole samples
 *                                          [60 → 603.4 ms]
 *   feedback, swell, character, mix   p/100   [35, 50, 30, 30]
 * The feedback control reaches a loop gain of 0.9 at 1. Lengths and the
 * per-sample envelope/damping coefficients were tuned at 44.1 kHz and
 * are rescaled for other rates. As in the original, the delay buffer
 * holds 2 s minus one sample, so the longest time is one sample short
 * of 2 s.
 */
#include <string.h>

#include "dsp_delay.h"
#include "bekkr/swell_echo.h"

#define BUF_LEN_REF 88200
static const int k_ap_len[3] = { 211, 397, 587 };

static const bk_param_info k_params[BK_SWELL_ECHO_NUM_PARAMS] = {
    { "time", "Time", "s",
      "Gap between repeats, from a slapback-ish 0.1 s to a cavernous 2 s.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.1f, 2.0f, 0.60342f, 0, NULL },
    { "feedback", "Feedback", "",
      "How many repeats: low gives a few echoes, high a long smeared "
      "trail that never quite runs away.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "swell", "Swell", "",
      "How slowly each echo fades in. 0 lets echoes through with their "
      "attack, 1 makes them bloom in gently.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "character", "Character", "",
      "Diffusion and fuzz in the feedback loop: low keeps repeats clear, "
      "high smears and roughens them with every pass.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is echo only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

size_t bk_swell_echo_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = bk_align16((size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float));
    for (int i = 0; i < 3; i++)
        total += bk_align16((size_t)bk_scale_len(k_ap_len[i], sample_rate) * sizeof(float));
    return total;
}

static void update_derived(bk_swell_echo *s, int param) {
    const int all = param < 0;
    double sr = s->sample_rate;
    if (all || param == BK_SWELL_ECHO_TIME) {
        int delay = (int)((double)s->params[BK_SWELL_ECHO_TIME] * sr);
        if (delay < 1) delay = 1;
        if (delay >= s->line.len) delay = s->line.len - 1;
        s->delay = delay;
    }

    if (all || param == BK_SWELL_ECHO_CHARACTER) {
        double char_n = s->params[BK_SWELL_ECHO_CHARACTER];
        s->diff_g = 0.4 + char_n * 0.4;
        /* Fuzz normalized to small-signal unity so it never inflates the
         * loop gain. */
        s->drive = 1.0 + char_n * 1.2;
        s->bias = 0.05 * char_n;
        s->s_tb = tanh(s->bias);
        s->fuzz_norm = s->drive * (1.0 - s->s_tb * s->s_tb);
    }

    s->fb = (double)s->params[BK_SWELL_ECHO_FEEDBACK] * 0.9;
    if (all || param == BK_SWELL_ECHO_SWELL)
        s->atk = bk_onepole_rescale((1.0 - (double)s->params[BK_SWELL_ECHO_SWELL]) * 0.0008
                                    + 0.00002, sr);
}

bk_status bk_swell_echo_init(bk_swell_echo *s, float sample_rate, void *memory,
                             size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_swell_echo_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    int len = bk_scale_len(BUF_LEN_REF, sample_rate);
    dsp_line_init(&s->line, (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)), len);
    for (int i = 0; i < 3; i++) {
        len = bk_scale_len(k_ap_len[i], sample_rate);
        dsp_line_init(&s->ap[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    s->rel = bk_onepole_rescale(0.005, sample_rate);
    s->damp = bk_onepole_rescale(0.3, sample_rate);

    for (int i = 0; i < BK_SWELL_ECHO_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_swell_echo_reset(s);
    return BK_OK;
}

void bk_swell_echo_reset(bk_swell_echo *s) {
    dsp_line_clear(&s->line);
    for (int i = 0; i < 3; i++) dsp_line_clear(&s->ap[i]);
    s->damp_state = 0.0;
    s->env = 0.0;
}

void bk_swell_echo_set_param(bk_swell_echo *s, int param, float value) {
    if (param < 0 || param >= BK_SWELL_ECHO_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_swell_echo_get_param(const bk_swell_echo *s, int param) {
    if (param < 0 || param >= BK_SWELL_ECHO_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

float bk_swell_echo_tick(bk_swell_echo *s, float input) {
    double x = dsp_line_tap(&s->line, s->delay);

    x = dsp_line_ap(&s->ap[0], x, s->diff_g);
    x = dsp_line_ap(&s->ap[1], x, s->diff_g * 0.85);
    x = dsp_line_ap(&s->ap[2], x, s->diff_g * 0.7);

    x = (tanh(x * s->drive + s->bias) - s->s_tb) / s->fuzz_norm;

    s->damp_state += s->damp * (x - s->damp_state);
    dsp_line_push(&s->line, (double)input + s->damp_state * s->fb);

    /* Bloom: the wet gain may not exceed env/|x|, so a sudden echo is
     * held back until the slow envelope rises to meet it. */
    double abs_x = fabs(x);
    s->env += ((abs_x > s->env) ? s->atk : s->rel) * (abs_x - s->env);
    double swell_gain;
    if (abs_x > 0.0001) {
        swell_gain = s->env / abs_x;
        if (swell_gain > 1.0) swell_gain = 1.0;
    } else {
        swell_gain = 0.0;
    }

    double mix = s->params[BK_SWELL_ECHO_MIX];
    return (float)((double)input * (1.0 - mix) + x * swell_gain * mix);
}

void bk_swell_echo_process(bk_swell_echo *s, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_swell_echo_tick(s, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_swell_echo_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_swell_echo_init((bk_swell_echo *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_swell_echo_reset((bk_swell_echo *)u); }
static void  g_set(void *u, int p, float v) { bk_swell_echo_set_param((bk_swell_echo *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_swell_echo_get_param((const bk_swell_echo *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_swell_echo_process((bk_swell_echo *)u, in[0], out[0], n);
}

const bk_unit_class bk_swell_echo_class = {
    .id = "swell_echo",
    .name = "Swell Echo",
    .category = "delay",
    .description = "Long free-time echo whose repeats smear through diffusion and fuzz "
        "and fade in rather than snap on. For ambient and cinematic blooms.",
    .references = "M. R. Schroeder, \"Natural Sounding Artificial Reverberation\", J. Audio "
        "Eng. Soc. 10(3), 1962.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_SWELL_ECHO_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_swell_echo),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
