/*
 * bk_level_meter_unit — see include/bekkr/level_meter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <string.h>

#include "internal.h"
#include "bekkr/level_meter.h"

static const bk_param_info k_params[BK_LEVEL_METER_NUM_PARAMS] = {
    { "fall", "Fall", "dB/s",
      "How fast the peak needle falls back: 20 is a typical digital meter, "
      "lower reads calmer, higher more nervous.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 200.0f, 20.0f, 0, NULL },
    { "hold", "Hold", "s",
      "How long the peak hold marker stays at the highest recent peak.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 10.0f, 1.5f, 0, NULL },
    { "window", "RMS Window", "s",
      "Averaging time of the RMS reading: 0.3 reads like a classic VU meter, "
      "shorter follows faster.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 3.0f, 0.3f, 0, NULL },
    { "clip", "Clip Level", "dBFS",
      "Samples at or over this level count as clips: 0 for full scale, a "
      "little lower to leave headroom for later stages.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -20.0f, 6.0f, 0.0f, 0, NULL },
};

static const bk_port_info k_inputs[2] = {
    { "in_left", "In L", "", "Left (or mono) input.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "in_right", "In R", "", "Right input.", BK_PORT_AUDIO, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[4] = {
    { "out_left", "Out L", "", "The left input, unchanged.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "The right input, unchanged.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "peak", "Peak", "", "Peak needle of the louder side, linear (1 = full scale).",
      BK_PORT_CONTROL, 0.0f, 4.0f },
    { "rms", "RMS", "", "RMS of the louder side, linear.", BK_PORT_CONTROL, 0.0f, 4.0f },
};

static void apply(bk_level_meter_unit *u) {
    bk_level_ballistics b = { u->params[BK_LEVEL_METER_FALL], u->params[BK_LEVEL_METER_HOLD],
                              u->params[BK_LEVEL_METER_WINDOW], u->params[BK_LEVEL_METER_CLIP] };
    bk_level_meter_set_ballistics(&u->meter, &b);
}

bk_status bk_level_meter_unit_init(bk_level_meter_unit *u, float sample_rate) {
    if (!u || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(u, 0, sizeof(*u));
    u->sample_rate = sample_rate;
    for (int i = 0; i < BK_LEVEL_METER_NUM_PARAMS; i++) u->params[i] = k_params[i].def;
    bk_level_meter_init(&u->meter, sample_rate);
    apply(u);
    return BK_OK;
}

void bk_level_meter_unit_reset(bk_level_meter_unit *u) { bk_level_meter_clear(&u->meter); }

void bk_level_meter_unit_set_param(bk_level_meter_unit *u, int param, float value) {
    if (param < 0 || param >= BK_LEVEL_METER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == u->params[param]) return;
    u->params[param] = v;
    apply(u);
}

float bk_level_meter_unit_get_param(const bk_level_meter_unit *u, int param) {
    if (param < 0 || param >= BK_LEVEL_METER_NUM_PARAMS) return 0.0f;
    return u->params[param];
}

void bk_level_meter_unit_process(bk_level_meter_unit *u, const float *in_l, const float *in_r,
                                 float *out_l, float *out_r, int frames) {
    bk_level_meter_process(&u->meter, in_l, in_r, frames);
    if (out_l != in_l) memmove(out_l, in_l, (size_t)frames * sizeof(float));
    if (out_r && in_r && out_r != in_r) memmove(out_r, in_r, (size_t)frames * sizeof(float));
    else if (out_r && !in_r) memmove(out_r, in_l, (size_t)frames * sizeof(float));
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls; (void)mem; (void)size;
    return bk_level_meter_unit_init((bk_level_meter_unit *)u, sr);
}
static void  g_reset(void *u) { bk_level_meter_unit_reset((bk_level_meter_unit *)u); }
static void  g_set(void *u, int p, float v) { bk_level_meter_unit_set_param((bk_level_meter_unit *)u, p, v); }
static float g_get(const void *u, int p) { return bk_level_meter_unit_get_param((const bk_level_meter_unit *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_level_meter_unit *m = (bk_level_meter_unit *)u;
    /* per sample, so the control outputs follow the needle */
    for (int i = 0; i < n; i++) {
        float l = in[0][i], r = in[1][i];
        bk_level_meter_tick(&m->meter, l, r);
        out[0][i] = l;
        out[1][i] = r;
        float p = fmaxf(m->meter.peak[0], m->meter.peak[1]);
        float ms = fmaxf(m->meter.mean_square[0], m->meter.mean_square[1]);
        out[2][i] = fminf(p, 4.0f);
        out[3][i] = fminf(sqrtf(ms), 4.0f);
    }
}

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_LEVEL;
    return &((bk_level_meter_unit *)u)->meter;
}

const bk_unit_class bk_level_meter_class = {
    .id = "level_meter",
    .name = "Level Meter",
    .category = "utility",
    .description = "Stereo level meter that passes audio through: falling peak needle with "
        "hold, RMS, highest peak and clip count since reset, readable from any thread; "
        "peak and RMS also come out as control signals.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 4,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_LEVEL_METER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_level_meter_unit),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
