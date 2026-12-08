/*
 * bk_clap — see include/bekkr/clap.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mapping from the original 0..100 controls (n = control / 100):
 *   tone    300 · 10^n Hz (was "tune")
 *   decay   0.05 + 1.45 · n² s
 *   tail    n (was "wet")
 *   spread  n
 *
 * Sample-rate notes: burst intervals are converted from ms at the actual
 * rate (truncated to whole samples, as in the original), and the noise
 * is scaled by sqrt(sr / 44.1 kHz) so the filtered level matches the
 * 44.1 kHz voicing (a no-op at 44.1 kHz).
 */
#include <string.h>

#include "drum_common.h"
#include "dsp_filter.h"
#include "bekkr/clap.h"

#define DEFAULT_SEED 0x434C0001u
#define CLAP_Q 2.5

static const bk_param_info k_params[BK_CLAP_NUM_PARAMS] = {
    { "tone", "Tone", "Hz",
      "Centre of the bandpass. Low is a thick, boxy clap, high a thin, "
      "papery snap.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 300.0f, 3000.0f, 948.68330f, 0, NULL },
    { "decay", "Decay", "s",
      "Time constant of the noise tail after the bursts: 0.05 is a dry "
      "clap, 1.5 a big room.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.05f, 1.5f, 0.227625f, 0, NULL },
    { "tail", "Tail", "",
      "Level of the tail relative to the bursts: 0 is bursts only, 1 a "
      "full reverberant tail.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "spread", "Spread", "",
      "Randomizes the timing between the bursts at each hit: 0 is a tight, "
      "even machine clap, 1 a scattered, sloppy group.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.25f, 0, NULL },
};

static void update_derived(bk_clap *c, int param) {
    const int all = param < 0;
    double sr = c->sample_rate;
    if (all || param == BK_CLAP_TONE) {
        double f = c->params[BK_CLAP_TONE];
        double max_hz = bk_drum_max_hz(sr);
        if (f > max_hz) f = max_hz;
        c->g = tan(BK_PI * f / sr);
    }
    if (all) c->burst_coef = bk_onepole_tau(0.008, sr);
    if (all || param == BK_CLAP_DECAY)
        c->tail_coef = bk_onepole_tau(c->params[BK_CLAP_DECAY], sr);
}

bk_status bk_clap_init(bk_clap *c, float sample_rate) {
    if (!c || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    c->seed = DEFAULT_SEED;
    c->noise_gain = bk_drum_noise_gain(sample_rate);
    for (int i = 0; i < BK_CLAP_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c, -1);
    bk_clap_reset(c);
    return BK_OK;
}

void bk_clap_reset(bk_clap *c) {
    for (int i = 0; i < 4; i++) c->burst_times[i] = 0;
    c->burst_idx = 4;
    c->samples_since = 0;
    c->velocity = 0.0;
    c->burst_env = c->tail_env = 0.0;
    c->svf[0] = c->svf[1] = 0.0;
    c->rng = c->seed;
}

void bk_clap_set_param(bk_clap *c, int param, float value) {
    if (param < 0 || param >= BK_CLAP_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c, param);
}

float bk_clap_get_param(const bk_clap *c, int param) {
    if (param < 0 || param >= BK_CLAP_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

void bk_clap_seed(bk_clap *c, uint32_t seed) {
    c->seed = seed ? seed : DEFAULT_SEED;
    c->rng = c->seed;
}

void bk_clap_trigger(bk_clap *c, float velocity) {
    static const double base_ms[3] = { 9.0, 10.0, 12.0 };
    double spread = c->params[BK_CLAP_SPREAD];
    int last = 0;
    c->burst_times[0] = 0;
    for (int k = 0; k < 3; k++) {
        double r = (double)(dsp_rng_31(&c->rng) % 1001) / 1000.0;
        double jitter = (r - 0.5) * spread * base_ms[k];
        double ms = base_ms[k] + jitter;
        if (ms < 1.0) ms = 1.0;
        last += (int)(ms * 0.001 * c->sample_rate);
        c->burst_times[k + 1] = last;
    }
    c->burst_idx = 0;
    c->samples_since = 0;
    c->velocity = bk_drum_velocity(velocity);
    c->burst_env = 0.0;
    c->tail_env = 0.0;
}

float bk_clap_tick(bk_clap *c) {
    if (c->burst_env < BK_DRUM_SILENT && c->tail_env < BK_DRUM_SILENT
        && c->burst_idx >= 4) return 0.0f;

    while (c->burst_idx < 4 && c->samples_since >= c->burst_times[c->burst_idx]) {
        if (c->burst_idx == 3) c->tail_env = c->velocity;  /* 4th hit starts the tail */
        c->burst_env = c->velocity;
        c->burst_idx++;
    }
    c->samples_since++;

    double noise = bk_drum_noise(&c->rng) * c->noise_gain;
    double amp = c->burst_env + c->tail_env * (double)c->params[BK_CLAP_TAIL];
    double sig = noise * amp;

    double v1, v2;
    dsp_svf_tick_gk(c->svf, sig, c->g, 1.0 / CLAP_Q, &v1, &v2);
    double out = tanh(v1 / sqrt(CLAP_Q) * 1.2);

    c->burst_env -= c->burst_coef * c->burst_env;
    c->tail_env -= c->tail_coef * c->tail_env;
    return (float)out;
}

void bk_clap_process(bk_clap *c, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_clap_tick(c);
}

int bk_clap_active(const bk_clap *c) {
    return c->burst_idx < 4 || c->burst_env >= BK_DRUM_SILENT || c->tail_env >= BK_DRUM_SILENT;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_clap_init((bk_clap *)u, sr);
}
static void  g_reset(void *u) { bk_clap_reset((bk_clap *)u); }
static void  g_set(void *u, int p, float v) { bk_clap_set_param((bk_clap *)u, p, v); }
static float g_get(const void *u, int p) { return bk_clap_get_param((const bk_clap *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_clap_process((bk_clap *)u, out[0], n);
}
static void  g_seed(void *u, uint32_t seed) { bk_clap_seed((bk_clap *)u, seed); }
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_clap_trigger((bk_clap *)u, vel);
}

static int   g_active(const void *u) { return bk_clap_active((const bk_clap *)u); }

const bk_unit_class bk_clap_class = {
    .id = "clap",
    .name = "Hand Clap",
    .category = "drum",
    .description = "Classic analog drum machine hand clap: four quick noise bursts "
        "and a room-like tail through a resonant bandpass, with adjustable "
        "timing looseness.",
    .references = "A. Simper, \"Solving the continuous SVF equations using "
        "trapezoidal integration and equivalent currents\", technical paper.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_CLAP_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_clap),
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
