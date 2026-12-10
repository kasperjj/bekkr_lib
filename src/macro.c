/*
 * bk_macro — see include/bekkr/macro.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/macro.h"

static const bk_param_info k_params[BK_MACRO_NUM_PARAMS] = {
    { "value", "Value", "",
      "The knob: what the output becomes (smoothed over ~5 ms).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "The value as a control signal, 0 .. 1.", BK_PORT_CONTROL, 0.0f, 1.0f },
};

bk_status bk_macro_init(bk_macro *m, float sample_rate) {
    if (!m || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(m, 0, sizeof(*m));
    m->params[BK_MACRO_VALUE] = k_params[BK_MACRO_VALUE].def;
    m->coef = bk_onepole_tau(0.005 / 3.0, sample_rate);
    return BK_OK;
}

void bk_macro_reset(bk_macro *m) { m->value = m->params[BK_MACRO_VALUE]; }

void bk_macro_set_param(bk_macro *m, int param, float value) {
    if (param < 0 || param >= BK_MACRO_NUM_PARAMS) return;
    m->params[param] = bk_param_sanitize(&k_params[param], value);
}

float bk_macro_get_param(const bk_macro *m, int param) {
    if (param < 0 || param >= BK_MACRO_NUM_PARAMS) return 0.0f;
    return m->params[param];
}

float bk_macro_tick(bk_macro *m) {
    m->value += m->coef * ((double)m->params[BK_MACRO_VALUE] - m->value);
    return (float)m->value;
}

void bk_macro_process(bk_macro *m, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_macro_tick(m);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls; (void)mem; (void)size;
    return bk_macro_init((bk_macro *)u, sr);
}
static void  g_reset(void *u) { bk_macro_reset((bk_macro *)u); }
static void  g_set(void *u, int p, float v) { bk_macro_set_param((bk_macro *)u, p, v); }
static float g_get(const void *u, int p) { return bk_macro_get_param((const bk_macro *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_macro_process((bk_macro *)u, out[0], n);
}

const bk_unit_class bk_macro_class = {
    .id = "macro",
    .name = "Macro",
    .category = "control",
    .description = "A knob as a control signal, 0 .. 1, smoothed so it never clicks. Inside "
        "a patch, expose it and modulate any number of params from it: one knob that "
        "opens the filter, adds drive and widens the chorus at once.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .inputs = NULL,
    .outputs = k_outputs,
    .num_params = BK_MACRO_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_macro),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
