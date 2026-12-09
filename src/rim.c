/*
 * bk_rim — see include/bekkr/rim.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mapping from the original 0..100 controls (n = control / 100):
 *   tune         200 · 15^n Hz
 *   click, body  n  (body was called "tone")
 *   decay        0.01 + 0.29 · n² s
 *
 * The click noise is unfiltered broadband, so unlike the filtered drum
 * voices it is not rescaled with the sample rate.
 */
#include <string.h>

#include "drum_common.h"
#include "bekkr/rim.h"

#define DEFAULT_SEED 0x52490001u

static const bk_param_info k_params[BK_RIM_NUM_PARAMS] = {
    { "tune", "Tune", "Hz",
      "Pitch of the woody tone. Low for rim shots and cross-sticks, high "
      "for wood blocks and knocks.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 200.0f, 3000.0f, 774.59667f, 0, NULL },
    { "click", "Click", "",
      "Level of the noise burst at the front: the stick attack.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "body", "Body", "",
      "Level of the pitched, slightly beating two-sine tone.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "decay", "Decay", "s",
      "Amp envelope time constant: 0.01 is a dry tick, 0.3 a ringing "
      "knock.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 0.3f, 0.028125f, 0, NULL },
};

static void update_derived(bk_rim *r, int param) {
    const int all = param < 0;
    double sr = r->sample_rate;
    if (all || param == BK_RIM_TUNE) {
        double freq_a = r->params[BK_RIM_TUNE];
        double freq_b = freq_a + 7.0;
        r->dt_a = freq_a / sr;
        r->dt_b = freq_b / sr;
    }
    if (all) r->click_coef = bk_onepole_tau(0.005, sr);
    if (all || param == BK_RIM_DECAY)
        r->amp_coef = bk_onepole_tau(r->params[BK_RIM_DECAY], sr);
}

bk_status bk_rim_init(bk_rim *r, float sample_rate) {
    if (!r || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(r, 0, sizeof(*r));
    r->sample_rate = sample_rate;
    r->seed = DEFAULT_SEED;
    for (int i = 0; i < BK_RIM_NUM_PARAMS; i++) r->params[i] = k_params[i].def;
    update_derived(r, -1);
    bk_rim_reset(r);
    return BK_OK;
}

void bk_rim_reset(bk_rim *r) {
    r->phase_a = r->phase_b = 0.0;
    r->amp_env = r->click_env = 0.0;
    r->rng = r->seed;
}

void bk_rim_set_param(bk_rim *r, int param, float value) {
    if (param < 0 || param >= BK_RIM_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == r->params[param]) return;
    r->params[param] = v;
    update_derived(r, param);
}

float bk_rim_get_param(const bk_rim *r, int param) {
    if (param < 0 || param >= BK_RIM_NUM_PARAMS) return 0.0f;
    return r->params[param];
}

void bk_rim_seed(bk_rim *r, uint32_t seed) {
    r->seed = seed ? seed : DEFAULT_SEED;
    r->rng = r->seed;
}

void bk_rim_trigger(bk_rim *r, float velocity) {
    r->phase_a = r->phase_b = 0.0;
    r->click_env = 1.0;
    r->amp_env = bk_drum_velocity(velocity);
}

float bk_rim_tick(bk_rim *r) {
    /* Quirk kept: the click envelope starts at 1 regardless of velocity,
     * so a velocity-0 trigger runs the noise generator for a few ms but
     * still outputs silence (everything is scaled by amp_env). */
    if (r->amp_env < BK_DRUM_SILENT && r->click_env < BK_DRUM_SILENT) return 0.0f;

    double tone = 0.5 * (sin(BK_TWO_PI * r->phase_a) + sin(BK_TWO_PI * r->phase_b));
    double noise = bk_drum_noise(&r->rng);
    double click = r->params[BK_RIM_CLICK];
    double body = r->params[BK_RIM_BODY];
    double out = (tone * body + noise * r->click_env * click) * r->amp_env;

    r->phase_a += r->dt_a;
    if (r->phase_a >= 1.0) r->phase_a -= 1.0;
    r->phase_b += r->dt_b;
    if (r->phase_b >= 1.0) r->phase_b -= 1.0;

    r->click_env -= r->click_coef * r->click_env;
    r->amp_env -= r->amp_coef * r->amp_env;
    return (float)out;
}

void bk_rim_process(bk_rim *r, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_rim_tick(r);
}

int bk_rim_active(const bk_rim *r) {
    return r->amp_env >= BK_DRUM_SILENT || r->click_env >= BK_DRUM_SILENT;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_rim_init((bk_rim *)u, sr);
}
static void  g_reset(void *u) { bk_rim_reset((bk_rim *)u); }
static void  g_set(void *u, int p, float v) { bk_rim_set_param((bk_rim *)u, p, v); }
static float g_get(const void *u, int p) { return bk_rim_get_param((const bk_rim *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_rim_process((bk_rim *)u, out[0], n);
}
static void  g_seed(void *u, uint32_t seed) { bk_rim_seed((bk_rim *)u, seed); }
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_rim_trigger((bk_rim *)u, vel);
}

static int   g_active(const void *u) { return bk_rim_active((const bk_rim *)u); }

const bk_unit_class bk_rim_class = {
    .id = "rim",
    .name = "Rim Shot",
    .category = "drum",
    .description = "Rim shot, cross-stick and wood block: two slightly detuned sines "
        "for a woody tone plus a short noise click for the stick attack.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_RIM_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_rim),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
    .seed = g_seed,
};
