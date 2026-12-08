/*
 * bk_env_follower — see include/bekkr/env_follower.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Merges the original's two followers: the in-chain one (rise 0.1 ..
 * 100 ms, fall 5 .. 1000 ms, |x| mapped −40 .. 0 dBFS → 0 .. 1 and
 * smoothed in that domain) and the external one, which was the same DSP
 * reading another chain's output with a ±20 dB level trim and a
 * pre-smoothing negate. In a library the host routes the source, so
 * both become one unit with `gain` and `invert`. Times are now in
 * seconds over a wider range; the floor and a linear response are new.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/env_follower.h"

static const char *const k_response_choices[] = { "dB", "Linear" };

static const bk_param_info k_params[BK_ENV_FOLLOWER_NUM_PARAMS] = {
    { "rise", "Rise", "s",
      "How fast the output climbs when the input gets louder. Short "
      "catches every transient; longer smooths them into swells.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0001f, 1.0f, 0.004f, 0, NULL },
    { "fall", "Fall", "s",
      "How slowly the output lets go when the input gets quieter. Short "
      "follows the rhythm closely; long gives a slow, breathing tail.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 10.0f, 0.3f, 0, NULL },
    { "gain", "Gain", "dB",
      "Input trim before detection: raise it for quiet sources so they "
      "reach the top of the range, lower it for hot ones.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "floor", "Floor", "dB",
      "Level that maps to 0 in the dB response (0 dBFS maps to 1). "
      "Higher floors ignore quiet material and give a punchier swing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -80.0f, -12.0f, -40.0f, 0, NULL },
    { "response", "Response", "",
      "dB follows perceived loudness across the floor .. 0 dBFS range; "
      "linear follows raw amplitude (quiet parts stay near 0).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_response_choices },
    { "invert", "Invert", "",
      "Output 1 at silence, dipping when the input is loud: sidechain "
      "ducking. The dip uses the rise time, the recovery the fall time.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static const bk_port_info k_inputs[1] = {
    { "in", "In", "", "Audio to follow.", BK_PORT_AUDIO, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[1] = {
    { "env", "Envelope", "", "Input level, 0 (silent / below the floor) .. 1 (0 dBFS).",
      BK_PORT_CONTROL, 0.0f, 1.0f },
};

static void update_derived(bk_env_follower *f) {
    const float *p = f->params;
    f->rise_coef = bk_onepole_tau(p[BK_ENV_FOLLOWER_RISE], f->sample_rate);
    f->fall_coef = bk_onepole_tau(p[BK_ENV_FOLLOWER_FALL], f->sample_rate);
    f->gain = pow(10.0, (double)p[BK_ENV_FOLLOWER_GAIN] / 20.0);
    f->floor_db = p[BK_ENV_FOLLOWER_FLOOR];
    f->floor_amp = pow(10.0, f->floor_db / 20.0);
    f->linear = (int)p[BK_ENV_FOLLOWER_RESPONSE] == BK_ENV_FOLLOWER_LINEAR;
    f->invert = p[BK_ENV_FOLLOWER_INVERT] >= 0.5f;
}

bk_status bk_env_follower_init(bk_env_follower *f, float sample_rate) {
    if (!f || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    for (int i = 0; i < BK_ENV_FOLLOWER_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f);
    bk_env_follower_reset(f);
    return BK_OK;
}

/* Back to the resting value: 0, or 1 when inverted. */
void bk_env_follower_reset(bk_env_follower *f) { f->env = f->invert ? 1.0 : 0.0; }

void bk_env_follower_set_param(bk_env_follower *f, int param, float value) {
    if (param < 0 || param >= BK_ENV_FOLLOWER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f);
}

float bk_env_follower_get_param(const bk_env_follower *f, int param) {
    if (param < 0 || param >= BK_ENV_FOLLOWER_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

float bk_env_follower_tick(bk_env_follower *f, float in) {
    double a = fabs((double)in) * f->gain;
    double level;
    if (f->linear) {
        level = a > 1.0 ? 1.0 : a;
    } else if (a <= f->floor_amp) {
        level = 0.0;
    } else {
        level = (20.0 * log10(a) - f->floor_db) / -f->floor_db;
        if (level > 1.0) level = 1.0;
    }
    double target = f->invert ? 1.0 - level : level;
    /* "Rise" is the response to the input getting louder, which moves
     * an inverted output down. */
    int louder = f->invert ? target < f->env : target > f->env;
    double coef = louder ? f->rise_coef : f->fall_coef;
    f->env += coef * (target - f->env);
    if (!(f->env >= 0.0)) f->env = 0.0;   /* also catches NaN input */
    if (f->env > 1.0) f->env = 1.0;
    return (float)f->env;
}

void bk_env_follower_process(bk_env_follower *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_env_follower_tick(f, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_env_follower_init((bk_env_follower *)u, sr);
}
static void  g_reset(void *u) { bk_env_follower_reset((bk_env_follower *)u); }
static void  g_set(void *u, int p, float v) { bk_env_follower_set_param((bk_env_follower *)u, p, v); }
static float g_get(const void *u, int p) { return bk_env_follower_get_param((const bk_env_follower *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_env_follower_process((bk_env_follower *)u, in[0], out[0], n);
}

const bk_unit_class bk_env_follower_class = {
    .id = "env_follower",
    .name = "Envelope Follower",
    .category = "control",
    .description = "Turns the loudness of an audio input into a 0 .. 1 control signal, "
        "with separate rise and fall times. Drive filters, sends or levels from a "
        "drum loop or voice; invert it for sidechain-style ducking.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_ENV_FOLLOWER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_env_follower),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
