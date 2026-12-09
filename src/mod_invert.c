/*
 * bk_mod_invert — see include/bekkr/mod_invert.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original ("flip") output 1 - x for its 0 .. 1 modulation values,
 * which in this library's bipolar convention is simply -x (the default
 * mode). The unipolar mode and the blend amount are new.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/mod_invert.h"

static const char *const k_mode_choices[] = { "Bipolar", "Unipolar" };

static const bk_param_info k_params[BK_MOD_INVERT_NUM_PARAMS] = {
    { "mode", "Mode", "",
      "Bipolar mirrors around 0 (-x), for LFOs and other -1 .. 1 sources. "
      "Unipolar mirrors around 0.5 (1 - x), for envelopes and other "
      "0 .. 1 sources.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_mode_choices },
    { "amount", "Amount", "",
      "Blend from the untouched input (0) to fully flipped (1).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static const bk_port_info k_inputs[1] = {
    { "in", "In", "", "Control signal to flip. Nominally -1 .. 1 (or 0 .. 1 in unipolar mode).",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "Flipped signal, clipped to -1 .. 1.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static void update_derived(bk_mod_invert *m) {
    double amt = m->params[BK_MOD_INVERT_AMOUNT];
    /* x + amt·(flip(x) − x) with flip(x) = −x (+ 1 when unipolar). */
    m->scale = 1.0 - 2.0 * amt;
    m->offset = (int)m->params[BK_MOD_INVERT_MODE] == BK_MOD_INVERT_UNIPOLAR ? amt : 0.0;
}

bk_status bk_mod_invert_init(bk_mod_invert *m, float sample_rate) {
    if (!m || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate;
    for (int i = 0; i < BK_MOD_INVERT_NUM_PARAMS; i++) m->params[i] = k_params[i].def;
    update_derived(m);
    return BK_OK;
}

void bk_mod_invert_reset(bk_mod_invert *m) { (void)m; }

void bk_mod_invert_set_param(bk_mod_invert *m, int param, float value) {
    if (param < 0 || param >= BK_MOD_INVERT_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == m->params[param]) return;
    m->params[param] = v;
    update_derived(m);
}

float bk_mod_invert_get_param(const bk_mod_invert *m, int param) {
    if (param < 0 || param >= BK_MOD_INVERT_NUM_PARAMS) return 0.0f;
    return m->params[param];
}

float bk_mod_invert_tick(bk_mod_invert *m, float in) {
    double y = m->scale * (double)in + m->offset;
    return (float)(y < -1.0 ? -1.0 : (y > 1.0 ? 1.0 : y));
}

void bk_mod_invert_process(bk_mod_invert *m, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_mod_invert_tick(m, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_mod_invert_init((bk_mod_invert *)u, sr);
}
static void  g_reset(void *u) { bk_mod_invert_reset((bk_mod_invert *)u); }
static void  g_set(void *u, int p, float v) { bk_mod_invert_set_param((bk_mod_invert *)u, p, v); }
static float g_get(const void *u, int p) { return bk_mod_invert_get_param((const bk_mod_invert *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_mod_invert_process((bk_mod_invert *)u, in[0], out[0], n);
}

const bk_unit_class bk_mod_invert_class = {
    .id = "mod_invert",
    .name = "Mod Invert",
    .category = "control",
    .description = "Flips a control signal so high becomes low: drive two params in "
        "opposition from one source. Bipolar (-x) for LFOs, unipolar (1 - x) for "
        "envelopes, with a blend amount.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_MOD_INVERT_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_mod_invert),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
