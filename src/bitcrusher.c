/*
 * bk_bitcrusher — see include/bekkr/bitcrusher.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs:
 *   crush k → bits = 16 − round(k·0.15)       (default 30 → 11 bits)
 *   rate  k → hold = 1 + round(k·0.49) samples at 44.1 kHz, here the
 *             target rate 44100 / hold Hz       (default 20 → 4009 Hz)
 *   drive k → gain 1 + k/100·5, here in dB      (default 20 → 2× → 6.02 dB)
 *   mix   k → k/100
 * A rate that divides the host rate evenly gives an integer hold, which
 * reproduces the original counter exactly; periods within 1e-4 of an
 * integer snap to it so float-rounded rates (e.g. 4009.09 Hz) do too.
 * Rates at or above the host rate disable the reduction.
 */
#include <string.h>

#include "internal.h"
#include "dsp_saturate.h"
#include "bekkr/bitcrusher.h"

static const bk_param_info k_params[BK_BITCRUSHER_NUM_PARAMS] = {
    { "bits", "Bits", "",
      "Bit depth. 16 is clean; lower values step the waveform audibly, "
      "down to a 1-bit square.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 16.0f, 11.0f, 0, NULL },
    { "rate", "Rate", "Hz",
      "Target sample rate. Lower rates add metallic staircase aliasing; at "
      "or above the host rate there is no reduction.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 500.0f, 48000.0f, 4009.0909f, 0, NULL },
    { "drive", "Drive", "dB",
      "Gain before quantization: pushes quiet material into the coarser "
      "steps.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 15.563f, 6.0206f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is clean, 1 is fully crushed.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_bitcrusher *c, int param) {
    const int all = param < 0;
    if (all || param == BK_BITCRUSHER_DRIVE)
        c->drive = pow(10.0, (double)c->params[BK_BITCRUSHER_DRIVE] / 20.0);
    if (all || param == BK_BITCRUSHER_BITS) {
        int bits = (int)c->params[BK_BITCRUSHER_BITS];
        c->half_levels = (double)(1 << (bits - 1));
    }
    if (all || param == BK_BITCRUSHER_RATE) {
        double period = c->sample_rate / (double)c->params[BK_BITCRUSHER_RATE];
        double whole = floor(period + 0.5);
        if (fabs(period - whole) < 1e-4) period = whole;
        if (period < 1.0) period = 1.0;
        c->hold_period = period;
    }
}

bk_status bk_bitcrusher_init(bk_bitcrusher *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    for (int i = 0; i < BK_BITCRUSHER_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c, -1);
    return BK_OK;
}

void bk_bitcrusher_reset(bk_bitcrusher *c) {
    c->hold_pos = 0.0;
    c->held = 0.0f;
}

void bk_bitcrusher_set_param(bk_bitcrusher *c, int param, float value) {
    if (param < 0 || param >= BK_BITCRUSHER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c, param);
}

float bk_bitcrusher_get_param(const bk_bitcrusher *c, int param) {
    if (param < 0 || param >= BK_BITCRUSHER_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

float bk_bitcrusher_tick(bk_bitcrusher *c, float input) {
    /* Sample-and-hold, then quantize the captured value. */
    if (dsp_hold_due(&c->hold_pos, c->hold_period)) {
        double driven = (double)input * c->drive;
        double q = round(driven * c->half_levels) / c->half_levels;
        if (q > 1.0)  q = 1.0;
        if (q < -1.0) q = -1.0;
        c->held = (float)q;
    }
    double mix = (double)c->params[BK_BITCRUSHER_MIX];
    return (float)((double)input * (1.0 - mix) + (double)c->held * mix);
}

void bk_bitcrusher_process(bk_bitcrusher *c, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_bitcrusher_tick(c, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_bitcrusher_init((bk_bitcrusher *)u, sr);
}
static void  g_reset(void *u) { bk_bitcrusher_reset((bk_bitcrusher *)u); }
static void  g_set(void *u, int p, float v) { bk_bitcrusher_set_param((bk_bitcrusher *)u, p, v); }
static float g_get(const void *u, int p) { return bk_bitcrusher_get_param((const bk_bitcrusher *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_bitcrusher_process((bk_bitcrusher *)u, in[0], out[0], n);
}

const bk_unit_class bk_bitcrusher_class = {
    .id = "bitcrusher",
    .name = "Bitcrusher",
    .category = "distortion",
    .description = "Lo-fi bit-depth and sample-rate reduction for vintage digital and "
        "early-sampler grit. Drive pushes quiet material into the coarser steps.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_BITCRUSHER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_bitcrusher),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
