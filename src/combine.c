/*
 * bk_combine — see include/bekkr/combine.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original offered add (averaged), multiply, min, max and sample &
 * hold on 0 .. 1 sources, defaulting unconnected inputs to 0.5. Here the
 * signals are bipolar (unconnected = 0), and sum, difference, a
 * comparator and per-input attenuverters are added.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/combine.h"

static const char *const k_op_choices[] = {
    "Average", "Sum", "Difference", "Multiply", "Min", "Max", "Greater", "Sample & Hold"
};

static const bk_param_info k_params[BK_COMBINE_NUM_PARAMS] = {
    { "op", "Operation", "",
      "Average, sum, difference (a - b), multiply, min, max, greater (1 "
      "while a > b, else 0) or sample & hold (a sampled on b's rising "
      "edges).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 7.0f, 0.0f, 8, k_op_choices },
    { "gain_a", "Gain A", "",
      "Attenuverter on input a before the operation: 1 as is, 0 off, "
      "-1 inverted.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 1.0f, 0, NULL },
    { "gain_b", "Gain B", "",
      "Attenuverter on input b before the operation: 1 as is, 0 off, "
      "-1 inverted.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 1.0f, 0, NULL },
};

static const bk_port_info k_inputs[2] = {
    { "a", "A", "", "First control input. Nominally -1 .. 1.", BK_PORT_CONTROL, -1.0f, 1.0f },
    { "b", "B", "", "Second control input; the trigger for sample & hold. Nominally -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "Result of the operation.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

bk_status bk_combine_init(bk_combine *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    for (int i = 0; i < BK_COMBINE_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    c->op = (int)c->params[BK_COMBINE_OP];
    bk_combine_reset(c);
    return BK_OK;
}

void bk_combine_reset(bk_combine *c) {
    c->held = 0.0;
    c->armed = 1;
}

void bk_combine_set_param(bk_combine *c, int param, float value) {
    if (param < 0 || param >= BK_COMBINE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    c->op = (int)c->params[BK_COMBINE_OP];
}

float bk_combine_get_param(const bk_combine *c, int param) {
    if (param < 0 || param >= BK_COMBINE_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

static double clip1(double x) { return x < -1.0 ? -1.0 : (x > 1.0 ? 1.0 : x); }

float bk_combine_tick(bk_combine *c, float in_a, float in_b) {
    double a = (double)in_a * c->params[BK_COMBINE_GAIN_A];
    double b = (double)in_b * c->params[BK_COMBINE_GAIN_B];
    double out;
    switch (c->op) {
    case BK_COMBINE_SUM:        out = clip1(a + b); break;
    case BK_COMBINE_DIFFERENCE: out = clip1(a - b); break;
    case BK_COMBINE_MULTIPLY:   out = a * b; break;
    case BK_COMBINE_MIN:        out = a < b ? a : b; break;
    case BK_COMBINE_MAX:        out = a > b ? a : b; break;
    case BK_COMBINE_GREATER:    out = a > b ? 1.0 : 0.0; break;
    case BK_COMBINE_SAMPLE_HOLD:
        if (c->armed && b >= 0.5) {
            c->held = a;
            c->armed = 0;
        } else if (b < 0.25) {
            c->armed = 1;
        }
        out = c->held;
        break;
    default:                    out = 0.5 * (a + b); break;
    }
    return (float)out;
}

void bk_combine_process(bk_combine *c, const float *a, const float *b, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_combine_tick(c, a[i], b[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_combine_init((bk_combine *)u, sr);
}
static void  g_reset(void *u) { bk_combine_reset((bk_combine *)u); }
static void  g_set(void *u, int p, float v) { bk_combine_set_param((bk_combine *)u, p, v); }
static float g_get(const void *u, int p) { return bk_combine_get_param((const bk_combine *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_combine_process((bk_combine *)u, in[0], in[1], out[0], n);
}

const bk_unit_class bk_combine_class = {
    .id = "combine",
    .name = "Mod Math",
    .category = "control",
    .description = "Combines two control signals: average, sum, difference, multiply, min, "
        "max, comparator, or sample & hold, with an attenuverter on each input. Build "
        "compound LFO motion, envelope-scaled modulation depth, or threshold gates.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 1,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_COMBINE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_combine),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
