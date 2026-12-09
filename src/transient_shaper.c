/*
 * bk_transient_shaper — see include/bekkr/transient_shaper.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping: the original -100..100 attack/sustain and 0..100
 * grit/crackle are divided by 100. The original drew crackle timing from
 * the C library's global rand(); here each instance has its own
 * generator (dsp_rng.h, used with the same modulo arithmetic), reseeded
 * on reset so a given input always crackles the same way.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/transient_shaper.h"

#define FAST_ATK_S 0.002
#define SLOW_ATK_S 0.080
#define REL_S      0.150

static const bk_param_info k_params[BK_TRANSIENT_SHAPER_NUM_PARAMS] = {
    { "attack", "Attack", "",
      "Spike of each hit: negative softens it toward nothing, positive "
      "makes it up to twice as hard. Steady tones are barely touched.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
    { "sustain", "Sustain", "",
      "Body after the hit: negative tightens it, positive stretches and "
      "lifts the tail.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -1.0f, 1.0f, 0.0f, 0, NULL },
    { "grit", "Grit", "",
      "Saturation that only bites on transients, so attacks crunch while "
      "the body stays clean.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "crackle", "Crackle", "",
      "Sparse random pops scattered through the body of the sound, up to "
      "a few hundred per second. Silence stays silent.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

bk_status bk_transient_shaper_init(bk_transient_shaper *t, float sample_rate) {
    if (!t || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(t, 0, sizeof(*t));
    t->sample_rate = sample_rate;
    t->fast_atk = bk_onepole_tau(FAST_ATK_S, sample_rate);
    t->slow_atk = bk_onepole_tau(SLOW_ATK_S, sample_rate);
    t->rel = bk_onepole_tau(REL_S, sample_rate);
    for (int i = 0; i < BK_TRANSIENT_SHAPER_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    bk_transient_shaper_reset(t);
    return BK_OK;
}

void bk_transient_shaper_reset(bk_transient_shaper *t) {
    t->env_fast = t->env_slow = 0.0;
    t->crackle_wait = 0;
    t->rng = dsp_rng_seed(t->seed);
}

void bk_transient_shaper_seed(bk_transient_shaper *t, uint32_t seed) {
    t->seed = seed;
    t->rng = dsp_rng_seed(seed);
}

void bk_transient_shaper_set_param(bk_transient_shaper *t, int param, float value) {
    if (param < 0 || param >= BK_TRANSIENT_SHAPER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == t->params[param]) return;
    t->params[param] = v;
}

float bk_transient_shaper_get_param(const bk_transient_shaper *t, int param) {
    if (param < 0 || param >= BK_TRANSIENT_SHAPER_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

float bk_transient_shaper_tick(bk_transient_shaper *t, float input) {
    double absin = fabs((double)input);

    t->env_fast += ((absin > t->env_fast) ? t->fast_atk : t->rel) * (absin - t->env_fast);
    t->env_slow += ((absin > t->env_slow) ? t->slow_atk : t->rel) * (absin - t->env_slow);

    double trans_amt = t->env_fast - t->env_slow;
    if (trans_amt < 0.0) trans_amt = 0.0;
    double trans_n = trans_amt > 1.0 ? 1.0 : trans_amt;
    double sustain_n = t->env_slow > 1.0 ? 1.0 : t->env_slow;

    /* Bipolar gains around 1, scaled by how much of each portion is
     * present right now. */
    double atk_gain = 1.0 + (double)t->params[BK_TRANSIENT_SHAPER_ATTACK] * trans_n;
    if (atk_gain < 0.0) atk_gain = 0.0;
    double sus_gain = 1.0 + (double)t->params[BK_TRANSIENT_SHAPER_SUSTAIN] * sustain_n;
    if (sus_gain < 0.0) sus_gain = 0.0;

    double total_env = t->env_fast;
    if (total_env < 1e-6) total_env = 1e-6;
    double trans_frac = trans_amt / total_env;
    double sus_frac = 1.0 - trans_frac;
    double shaped = (double)input * (trans_frac * atk_gain + sus_frac * sus_gain);

    /* Grit: tanh whose drive follows the transient amount. */
    double grit_n = t->params[BK_TRANSIENT_SHAPER_GRIT];
    if (grit_n > 0.001) {
        double grit_drive = 1.0 + grit_n * trans_n * 12.0;
        if (grit_drive > 1.001) {
            double driven = tanh(shaped * grit_drive) / sqrt(grit_drive);
            shaped = shaped * (1.0 - trans_n * grit_n) + driven * (trans_n * grit_n);
        }
    }

    /* Crackle: exponentially jittered pops, density ∝ crackle². */
    double crackle_n = t->params[BK_TRANSIENT_SHAPER_CRACKLE];
    if (crackle_n > 0.001 && sustain_n > 0.005) {
        if (t->crackle_wait <= 0) {
            double rate = crackle_n * crackle_n * 400.0;
            if (rate < 1.0) rate = 1.0;
            double avg_interval = t->sample_rate / rate;
            double r = (double)(dsp_rng_31(&t->rng) % 1000 + 1) / 1000.0;
            t->crackle_wait = (int)(avg_interval * (-log(r)));
            if (t->crackle_wait < 1) t->crackle_wait = 1;
            double sign = (dsp_rng_31(&t->rng) & 1) ? 1.0 : -1.0;
            double mag = sustain_n * (0.3 + 0.7 * ((double)(dsp_rng_31(&t->rng) % 1000) / 1000.0));
            shaped += sign * mag * crackle_n;
        }
        t->crackle_wait--;
    }

    if (shaped > 4.0) shaped = 4.0;
    if (shaped < -4.0) shaped = -4.0;
    return (float)shaped;
}

void bk_transient_shaper_process(bk_transient_shaper *t, const float *in, float *out,
                                 int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_transient_shaper_tick(t, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_transient_shaper_init((bk_transient_shaper *)u, sr);
}
static void  g_reset(void *u) { bk_transient_shaper_reset((bk_transient_shaper *)u); }
static void  g_set(void *u, int p, float v) {
    bk_transient_shaper_set_param((bk_transient_shaper *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_transient_shaper_get_param((const bk_transient_shaper *)u, p);
}
static void  g_seed(void *u, uint32_t seed) {
    bk_transient_shaper_seed((bk_transient_shaper *)u, seed);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_transient_shaper_process((bk_transient_shaper *)u, in[0], out[0], n);
}

const bk_unit_class bk_transient_shaper_class = {
    .id = "transient_shaper",
    .name = "Transient Shaper",
    .category = "dynamics",
    .description = "Level-independent attack and sustain shaping, plus grit that only "
        "crunches the transients and crackle that dusts the body with pops. Great "
        "on drums.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_TRANSIENT_SHAPER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_transient_shaper),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
