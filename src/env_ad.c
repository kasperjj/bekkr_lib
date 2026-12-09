/*
 * bk_env_ad — see include/bekkr/env_ad.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The original ran its stages per UI frame (~60 Hz) with times in
 * centiseconds (10 ms .. 5 s) and curves −9 .. 9 bending progress as
 * p^(2^(c/3)); restarting always jumped to zero. Here the envelope runs
 * per sample, times are in seconds over a wider range, the curve is
 * −1 .. 1 with the same exponent span (c = 9·curve), and retriggers
 * continue from the current level unless `trigger` asks for a reset.
 * Velocity sensitivity is new.
 */
#include <string.h>

#include "internal.h"
#include "env_common.h"
#include "bekkr/env_ad.h"

static const char *const k_trigger_choices[] = DSP_ENV_TRIGGER_LABELS;

static const bk_param_info k_params[BK_ENV_AD_NUM_PARAMS] = {
    DSP_ENV_ATTACK_INFO,
    DSP_ENV_CURVE_INFO("attack_curve", "Attack Curve", "rise"),
    { "decay", "Decay", "s",
      "Time to fall from the peak back to zero. The fall starts as soon "
      "as the attack ends, however long the note is held.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 30.0f, 0.2f, 0, NULL },
    DSP_ENV_CURVE_INFO("decay_curve", "Decay Curve", "fall"),
    DSP_ENV_VELOCITY_INFO,
    DSP_ENV_TRIGGER_INFO(k_trigger_choices),
};

static const bk_port_info k_outputs[1] = {
    { "env", "Envelope", "", "Envelope level, 0 at rest up to the peak (1 at full velocity).",
      BK_PORT_CONTROL, 0.0f, 1.0f },
};

static void update_derived(bk_env_ad *u) {
    dsp_env *e = &u->env;
    const float *p = u->params;
    e->kind = DSP_ENV_AD;
    e->attack_inc = dsp_env_inc(p[BK_ENV_AD_ATTACK], u->sample_rate);
    e->attack_k = dsp_env_curve_k(p[BK_ENV_AD_ATTACK_CURVE]);
    e->decay_inc = dsp_env_inc(p[BK_ENV_AD_DECAY], u->sample_rate);
    e->decay_k = dsp_env_curve_k(p[BK_ENV_AD_DECAY_CURVE]);
    e->release_inc = e->decay_inc;
    e->release_k = e->decay_k;
    e->sustain = 0.0;
    e->velocity_amount = p[BK_ENV_AD_VELOCITY];
    e->trigger = (int)p[BK_ENV_AD_TRIGGER];
}

bk_status bk_env_ad_init(bk_env_ad *u, float sample_rate) {
    if (!u || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(u, 0, sizeof(*u));
    u->sample_rate = sample_rate;
    for (int i = 0; i < BK_ENV_AD_NUM_PARAMS; i++) u->params[i] = k_params[i].def;
    update_derived(u);
    dsp_env_reset(&u->env);
    return BK_OK;
}

void bk_env_ad_reset(bk_env_ad *u) { dsp_env_reset(&u->env); }

void bk_env_ad_set_param(bk_env_ad *u, int param, float value) {
    if (param < 0 || param >= BK_ENV_AD_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == u->params[param]) return;
    u->params[param] = v;
    update_derived(u);
}

float bk_env_ad_get_param(const bk_env_ad *u, int param) {
    if (param < 0 || param >= BK_ENV_AD_NUM_PARAMS) return 0.0f;
    return u->params[param];
}

void bk_env_ad_note_on(bk_env_ad *u, float frequency, float velocity) {
    dsp_env_note_on(&u->env, frequency, velocity);
}
void bk_env_ad_note_off(bk_env_ad *u, float frequency) { dsp_env_note_off(&u->env, frequency); }
void bk_env_ad_gate(bk_env_ad *u, int on, float velocity) { dsp_env_gate(&u->env, on, velocity); }
int  bk_env_ad_active(const bk_env_ad *u) { return u->env.stage != DSP_ENV_IDLE; }

float bk_env_ad_tick(bk_env_ad *u) { return (float)dsp_env_tick(&u->env); }

void bk_env_ad_process(bk_env_ad *u, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = (float)dsp_env_tick(&u->env);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_env_ad_init((bk_env_ad *)u, sr);
}
static void  g_reset(void *u) { bk_env_ad_reset((bk_env_ad *)u); }
static void  g_set(void *u, int p, float v) { bk_env_ad_set_param((bk_env_ad *)u, p, v); }
static float g_get(const void *u, int p) { return bk_env_ad_get_param((const bk_env_ad *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_env_ad_process((bk_env_ad *)u, out[0], n);
}
static void g_note_on(void *u, float hz, float vel) { bk_env_ad_note_on((bk_env_ad *)u, hz, vel); }
static void g_note_off(void *u, float hz) { bk_env_ad_note_off((bk_env_ad *)u, hz); }
static int  g_active(const void *u) { return bk_env_ad_active((const bk_env_ad *)u); }

const bk_unit_class bk_env_ad_class = {
    .id = "env_ad",
    .name = "AD Envelope",
    .category = "control",
    .description = "Attack-decay envelope fired by every note: rises, then falls straight "
        "back, whatever the note length. Plucks, percussive filter sweeps, swells. "
        "Per-stage curves from snappy to soft; optional velocity; retrigger, reset "
        "or legato. Outputs 0 .. 1.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .outputs = k_outputs,
    .num_params = BK_ENV_AD_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_env_ad),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .active = g_active,
};
