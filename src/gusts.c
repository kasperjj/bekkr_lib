/*
 * bk_gusts — see include/bekkr/gusts.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * From the original gust: gusts per minute, intensity, and a wildness
 * macro setting both gust length (1 + 5·wildness s, at most 90 % of the
 * spacing) and turbulence; envelope 40 % rise / 20 % plateau / 40 %
 * fall; output = envelope · intensity + envelope · wildness · noise.
 * The original fired on a strict metronome and drew its noise once per
 * video frame through a one-pole whose coefficient rose with
 * wildness². Here: gaps are randomized (regularity), each gust's
 * length and strength vary with wildness, ramps are raised-cosine
 * instead of linear, the turbulence is a smoothly interpolated random
 * signal whose speed rises with wildness² (0.4 .. 30 Hz) at full
 * depth at any speed, note_on triggers a gust, and the smooth envelope
 * is a second output.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/gusts.h"

static const bk_param_info k_params[BK_GUSTS_NUM_PARAMS] = {
    { "rate", "Rate", "per min",
      "Average number of gusts per minute: 1 is an occasional breath of "
      "wind, 20 a blustery day.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.5f, 60.0f, 4.0f, 0, NULL },
    { "intensity", "Intensity", "",
      "Strength of the gusts, the height of the swell.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "wildness", "Wildness", "",
      "0: brief, even, gentle bumps. 1: long gusts of varying strength "
      "with fast, erratic turbulence inside.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
    { "regularity", "Regularity", "",
      "Spacing of the gusts: 1 is a steady pulse, 0 is as unpredictable as "
      "real wind, with lulls and quick successions.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

static void update_derived(bk_gusts *g) {
    double w = g->params[BK_GUSTS_WILDNESS];
    g->noise_inc = (0.4 + 30.0 * w * w) / g->sample_rate;
}

static double mean_interval_s(const bk_gusts *g) {
    return 60.0 / (double)g->params[BK_GUSTS_RATE];
}

/* Gap to the next gust: mean interval × (regularity + (1 − regularity)
 * · E), E exponential with mean 1 (capped at 4). */
static double draw_interval_s(bk_gusts *g) {
    double reg = g->params[BK_GUSTS_REGULARITY];
    double e = -log(1.0 - dsp_rng_unit(&g->rng));
    if (e > 4.0) e = 4.0;
    return mean_interval_s(g) * (reg + (1.0 - reg) * e);
}

/* Envelope over a gust, t 0 .. 1: raised-cosine rise over the first
 * 40 %, plateau, raised-cosine fall over the last 40 %. */
static double envelope(double t) {
    if (t <= 0.0 || t >= 1.0) return 0.0;
    if (t < 0.4) return 0.5 - 0.5 * cos(BK_PI * t / 0.4);
    if (t < 0.6) return 1.0;
    return 0.5 - 0.5 * cos(BK_PI * (1.0 - t) / 0.4);
}

static void start_gust(bk_gusts *g, double peak) {
    double w = g->params[BK_GUSTS_WILDNESS];
    double len = (1.0 + 5.0 * w) * (1.0 + 0.5 * w * dsp_rng_bipolar(&g->rng));
    double max_len = 0.9 * mean_interval_s(g);
    if (len > max_len) len = max_len;
    if (len < 0.05) len = 0.05;
    /* Join the rise at the current level, so a gust triggered while
     * another blows does not jump. */
    double level = (peak > 0.0) ? g->env / peak : 0.0;
    if (level > 1.0) level = 1.0;
    g->pos = (level > 0.0) ? 0.4 * acos(1.0 - 2.0 * level) / BK_PI : 0.0;
    g->len = len;
    g->peak = peak;
}

bk_status bk_gusts_init(bk_gusts *g, float sample_rate) {
    if (!g || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    for (int i = 0; i < BK_GUSTS_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    g->seed = dsp_rng_seed(0);
    update_derived(g);
    bk_gusts_reset(g);
    return BK_OK;
}

void bk_gusts_reset(bk_gusts *g) {
    g->rng = g->seed;
    g->pos = 1.0;          /* calm */
    g->len = 1.0;
    g->peak = 0.0;
    g->env = 0.0;
    g->n_prev = dsp_rng_bipolar(&g->rng);
    g->n_next = dsp_rng_bipolar(&g->rng);
    g->n_phase = 0.0;
    /* First gust somewhere within the first average gap. */
    g->until_next = dsp_rng_unit(&g->rng) * mean_interval_s(g) * g->sample_rate;
}

void bk_gusts_seed(bk_gusts *g, uint32_t seed) {
    g->seed = dsp_rng_seed(seed);
    g->rng = g->seed;
}

void bk_gusts_set_param(bk_gusts *g, int param, float value) {
    if (param < 0 || param >= BK_GUSTS_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == g->params[param]) return;
    g->params[param] = v;
    update_derived(g);
    /* A faster rate should not wait out a gap drawn for a slow one. */
    double cap = 4.0 * mean_interval_s(g) * g->sample_rate;
    if (param == BK_GUSTS_RATE && g->until_next > cap) g->until_next = cap;
}

float bk_gusts_get_param(const bk_gusts *g, int param) {
    if (param < 0 || param >= BK_GUSTS_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

void bk_gusts_trigger(bk_gusts *g, float strength) {
    double s = (strength > 0.0f) ? (strength < 1.0f ? (double)strength : 1.0) : 0.0;
    start_gust(g, (double)g->params[BK_GUSTS_INTENSITY] * s);
}

float bk_gusts_tick(bk_gusts *g, float *env_out) {
    /* Scheduler. */
    g->until_next -= 1.0;
    if (g->until_next <= 0.0) {
        double w = g->params[BK_GUSTS_WILDNESS];
        double peak = g->params[BK_GUSTS_INTENSITY] * (1.0 - 0.35 * w * dsp_rng_unit(&g->rng));
        start_gust(g, peak);
        double gap = draw_interval_s(g);
        if (gap < g->len) gap = g->len;
        g->until_next += gap * g->sample_rate;
    }

    /* Envelope. */
    double env = 0.0;
    if (g->pos < 1.0) {
        env = envelope(g->pos) * g->peak;
        g->pos += 1.0 / (g->len * g->sample_rate);
    }
    g->env = env;

    /* Turbulence: smoothly interpolated random targets. */
    double t = g->n_phase;
    double n = g->n_prev + (g->n_next - g->n_prev) * t * t * (3.0 - 2.0 * t);
    g->n_phase += g->noise_inc;
    if (g->n_phase >= 1.0) {
        g->n_phase -= floor(g->n_phase);
        g->n_prev = g->n_next;
        g->n_next = dsp_rng_bipolar(&g->rng);
    }

    double wild = g->params[BK_GUSTS_WILDNESS];
    double shape = (g->pos < 1.0) ? envelope(g->pos) : 0.0;   /* 0 .. 1 */
    double out = env + 0.5 * shape * wild * n;
    if (out < 0.0) out = 0.0;
    if (out > 1.0) out = 1.0;
    if (env_out) *env_out = (float)env;
    return (float)out;
}

void bk_gusts_process(bk_gusts *g, float *out, float *envelope_out, int frames) {
    for (int i = 0; i < frames; i++) {
        float e;
        out[i] = bk_gusts_tick(g, &e);
        if (envelope_out) envelope_out[i] = e;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[2] = {
    { "out", "Out", "", "The gusts with turbulence, 0 (calm) .. 1.",
      BK_PORT_CONTROL, 0.0f, 1.0f },
    { "envelope", "Envelope", "", "The smooth swell of each gust without turbulence, 0 .. 1.",
      BK_PORT_CONTROL, 0.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_gusts_init((bk_gusts *)u, sr);
}
static void  g_reset(void *u) { bk_gusts_reset((bk_gusts *)u); }
static void  g_set(void *u, int p, float v) { bk_gusts_set_param((bk_gusts *)u, p, v); }
static float g_get(const void *u, int p) { return bk_gusts_get_param((const bk_gusts *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_gusts_process((bk_gusts *)u, out[0], out[1], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_gusts_trigger((bk_gusts *)u, vel);
}
static void  g_seed(void *u, uint32_t s) { bk_gusts_seed((bk_gusts *)u, s); }

const bk_unit_class bk_gusts_class = {
    .id = "gusts",
    .name = "Gusts",
    .category = "control",
    .description = "Wind-gust modulator: a calm baseline that now and then swells into a "
        "turbulent gust and settles again. Average gusts per minute, regular or "
        "unpredictable spacing, strength, and a wildness macro for length, variety "
        "and turbulence. Notes trigger gusts; the smooth swell is a second output.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 2,
    .outputs = k_outputs,
    .num_params = BK_GUSTS_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_gusts),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .seed = g_seed,
};
