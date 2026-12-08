/*
 * bk_phaser — see include/bekkr/phaser.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original integer controls:
 *   stages   = index 0..3 → 4, 6, 8, 10 stages (default 6)
 *   sweep    = p/127 (default 64 → 0.504)
 *   feedback = p/100, which the original capped at 0.95; the range here
 *              stops at 0.95 so the whole knob is live
 *   mix      = p/100
 * Stage corner frequencies are capped at 0.49·sample rate (only reached
 * below ~39 kHz by the top stages) to keep the allpasses stable.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/phaser.h"

static const char *const k_stage_choices[] = { "4", "6", "8", "10" };
static const int k_stage_counts[4] = { 4, 6, 8, 10 };

/* Per-stage corner range, Hz. */
static const double k_stage_min[BK_PHASER_MAX_STAGES] = {
    32, 68, 96, 212, 320, 480, 640, 960, 1280, 1600
};
static const double k_stage_max[BK_PHASER_MAX_STAGES] = {
    1500, 3400, 4800, 7200, 9600, 12000, 14400, 16800, 18000, 19200
};

static const bk_param_info k_params[BK_PHASER_NUM_PARAMS] = {
    { "stages", "Stages", "",
      "Number of allpass stages: 4 is subtle, 10 a deep, thick notch "
      "pattern.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 1.0f, 4, k_stage_choices },
    { "sweep", "Sweep", "",
      "Position of the notches. Modulate with a slow LFO for the classic "
      "swirl.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 64.0f / 127.0f, 0, NULL },
    { "feedback", "Feedback", "",
      "Sharpens the peaks between the notches toward a vowel-like "
      "resonance.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 0.95f, 0.5f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance. 0.5 gives the deepest notches.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_phaser *p) {
    p->num_stages = k_stage_counts[(int)p->params[BK_PHASER_STAGES]];
    double sweep = p->params[BK_PHASER_SWEEP];
    double lim = 0.49 * p->sample_rate;
    /* Only the stages in use; a stage-count change recomputes them. */
    for (int s = 0; s < p->num_stages; s++) {
        double hz = k_stage_min[s] * pow(k_stage_max[s] / k_stage_min[s], sweep);
        if (hz > lim) hz = lim;
        double w = tan(BK_PI * hz / p->sample_rate);
        p->coef[s] = (1.0 - w) / (1.0 + w);
    }
}

bk_status bk_phaser_init(bk_phaser *p, float sample_rate) {
    if (!p || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;
    for (int i = 0; i < BK_PHASER_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    update_derived(p);
    return BK_OK;
}

void bk_phaser_reset(bk_phaser *p) {
    memset(p->ap, 0, sizeof(p->ap));
    p->fb = 0.0;
}

void bk_phaser_set_param(bk_phaser *p, int param, float value) {
    if (param < 0 || param >= BK_PHASER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == p->params[param]) return;
    p->params[param] = v;
    if (param == BK_PHASER_STAGES || param == BK_PHASER_SWEEP) update_derived(p);
}

float bk_phaser_get_param(const bk_phaser *p, int param) {
    if (param < 0 || param >= BK_PHASER_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

float bk_phaser_tick(bk_phaser *p, float input) {
    double feedback = p->params[BK_PHASER_FEEDBACK];
    double mix = p->params[BK_PHASER_MIX];
    double x = (double)input - tanh(p->fb * feedback * 1.5);
    for (int s = 0; s < p->num_stages; s++) {
        double c = p->coef[s];
        double y = -c * x + p->ap[s];
        p->ap[s] = x + c * y;
        x = y;
    }
    p->fb = x;
    return (float)((1.0 - mix) * (double)input + mix * x);
}

void bk_phaser_process(bk_phaser *p, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_phaser_tick(p, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_phaser_init((bk_phaser *)u, sr);
}
static void  g_reset(void *u) { bk_phaser_reset((bk_phaser *)u); }
static void  g_set(void *u, int p, float v) { bk_phaser_set_param((bk_phaser *)u, p, v); }
static float g_get(const void *u, int p) { return bk_phaser_get_param((const bk_phaser *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_phaser_process((bk_phaser *)u, in[0], out[0], n);
}

const bk_unit_class bk_phaser_class = {
    .id = "phaser",
    .name = "Phaser",
    .category = "modulation",
    .description = "Analog-style phaser: sweeping notches, smoother and hollower than a "
        "flanger. Modulate the sweep for the classic swirl; feedback adds a "
        "vowel-like edge.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_PHASER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_phaser),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
