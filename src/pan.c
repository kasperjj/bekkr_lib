/*
 * bk_pan — see include/bekkr/pan.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/pan.h"

static const char *const k_laws[] = { "Constant power", "Balance", "Linear" };

static const bk_param_info k_params[BK_PAN_NUM_PARAMS] = {
    { "pan", "Pan", "",
      "Position: -1 hard left, 0 centre, 1 hard right. Modulate it from an "
      "LFO for auto-pan.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
    { "law", "Law", "",
      "Constant power keeps loudness steady as the source moves (-3 dB per "
      "side at centre); balance leaves both sides at unity in the centre and "
      "fades the far side; linear sums to unity (-6 dB per side at centre).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_laws },
};

static const bk_port_info k_inputs[1] = {
    { "in", "In", "", "Mono audio to place.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

static void update_derived(bk_pan *p) {
    double pan = p->params[BK_PAN_PAN];
    switch ((int)p->params[BK_PAN_LAW]) {
    case BK_PAN_BALANCE:
        p->gain_l = pan > 0.0 ? 1.0 - pan : 1.0;
        p->gain_r = pan < 0.0 ? 1.0 + pan : 1.0;
        break;
    case BK_PAN_LINEAR:
        p->gain_l = 0.5 * (1.0 - pan);
        p->gain_r = 0.5 * (1.0 + pan);
        break;
    default: {
        double theta = (pan + 1.0) * (BK_PI * 0.25);
        p->gain_l = cos(theta);
        p->gain_r = sin(theta);
        /* Exact zeros at the hard positions (cos(π/2) is ~6e-17). */
        if (pan >= 1.0) p->gain_l = 0.0;
        if (pan <= -1.0) p->gain_r = 0.0;
        break;
    }
    }
}

bk_status bk_pan_init(bk_pan *p, float sample_rate) {
    if (!p || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;
    for (int i = 0; i < BK_PAN_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    update_derived(p);
    return BK_OK;
}

void bk_pan_reset(bk_pan *p) { (void)p; }

void bk_pan_set_param(bk_pan *p, int param, float value) {
    if (param < 0 || param >= BK_PAN_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == p->params[param]) return;
    p->params[param] = v;
    update_derived(p);
}

float bk_pan_get_param(const bk_pan *p, int param) {
    if (param < 0 || param >= BK_PAN_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

void bk_pan_gains(const bk_pan *p, float *gain_l, float *gain_r) {
    if (gain_l) *gain_l = (float)p->gain_l;
    if (gain_r) *gain_r = (float)p->gain_r;
}

void bk_pan_tick(bk_pan *p, float in, float *out_l, float *out_r) {
    double x = in;
    *out_l = (float)(x * p->gain_l);
    *out_r = (float)(x * p->gain_r);
}

void bk_pan_process(bk_pan *p, const float *in, float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        double x = in[i];
        out_l[i] = (float)(x * p->gain_l);
        out_r[i] = (float)(x * p->gain_r);
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_pan_init((bk_pan *)u, sr);
}
static void  g_reset(void *u) { bk_pan_reset((bk_pan *)u); }
static void  g_set(void *u, int p, float v) { bk_pan_set_param((bk_pan *)u, p, v); }
static float g_get(const void *u, int p) { return bk_pan_get_param((const bk_pan *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_pan_process((bk_pan *)u, in[0], out[0], out[1], n);
}

const bk_unit_class bk_pan_class = {
    .id = "pan",
    .name = "Pan",
    .category = "stereo",
    .description = "Places a mono signal in the stereo field with a constant-power, "
        "balance or linear law. Exact per sample, so it follows audio-rate modulation: "
        "give each voice in a patch its own place, or auto-pan from an LFO.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 2,
    .inputs = k_inputs,
    .num_params = BK_PAN_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_pan),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
