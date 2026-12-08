/*
 * bk_slew — see include/bekkr/slew.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original was a one-pole lag updated per UI frame with a single
 * `speed` (half-life 5 ms .. 3 s, output clamped to 0 .. 1). Here it
 * runs per sample with separate rise and fall times, a linear
 * (constant-rate) mode, and passes any range.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/slew.h"

static const char *const k_mode_choices[] = { "Exponential", "Linear" };

static const bk_param_info k_params[BK_SLEW_NUM_PARAMS] = {
    { "rise", "Rise", "s",
      "Time for upward moves. 0 lets rises through instantly.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 10.0f, 0.5f, 0, NULL },
    { "fall", "Fall", "s",
      "Time for downward moves. 0 lets falls through instantly.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 10.0f, 0.5f, 0, NULL },
    { "mode", "Mode", "",
      "Exponential eases into the target (reaching ~95% of a step in the "
      "set time); linear moves at a constant rate (a step of 1.0 takes "
      "the set time, bigger steps longer).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_mode_choices },
};

static const bk_port_info k_inputs[1] = {
    { "in", "In", "", "Control signal to slew. Nominally -1 .. 1; any range passes.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "Slewed copy of the input, in the input's range.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};

/* Per-sample coefficient (exponential) or step (linear) for `t` s. */
static double rate_for(const bk_slew *s, double t) {
    if (s->linear) return t > 0.0 ? 1.0 / (t * s->sample_rate) : INFINITY;
    return t > 0.0 ? bk_onepole_tau(t / 3.0, s->sample_rate) : 1.0;
}

static void update_derived(bk_slew *s) {
    s->linear = (int)s->params[BK_SLEW_MODE] == BK_SLEW_LINEAR;
    s->up = rate_for(s, s->params[BK_SLEW_RISE]);
    s->down = rate_for(s, s->params[BK_SLEW_FALL]);
}

bk_status bk_slew_init(bk_slew *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_SLEW_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s);
    return BK_OK;
}

void bk_slew_reset(bk_slew *s) { s->value = 0.0; }

void bk_slew_set_param(bk_slew *s, int param, float value) {
    if (param < 0 || param >= BK_SLEW_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s);
}

float bk_slew_get_param(const bk_slew *s, int param) {
    if (param < 0 || param >= BK_SLEW_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

float bk_slew_tick(bk_slew *s, float in) {
    double x = (double)in;
    if (x != x) x = s->value;   /* hold on NaN */
    double d = x - s->value;
    if (s->linear) {
        double step = d > 0.0 ? s->up : s->down;
        if (d > step) d = step;
        else if (d < -step) d = -step;
        s->value += d;
    } else {
        s->value += (d > 0.0 ? s->up : s->down) * d;
    }
    return (float)s->value;
}

void bk_slew_process(bk_slew *s, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_slew_tick(s, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_slew_init((bk_slew *)u, sr);
}
static void  g_reset(void *u) { bk_slew_reset((bk_slew *)u); }
static void  g_set(void *u, int p, float v) { bk_slew_set_param((bk_slew *)u, p, v); }
static float g_get(const void *u, int p) { return bk_slew_get_param((const bk_slew *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_slew_process((bk_slew *)u, in[0], out[0], n);
}

const bk_unit_class bk_slew_class = {
    .id = "slew",
    .name = "Slew",
    .category = "control",
    .description = "Smooths a control signal: the output follows the input but can't move "
        "faster than the rise and fall times allow. Glide stepped sequences, tame "
        "jumpy random sources, stretch envelope tails. Exponential or linear.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_SLEW_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_slew),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
