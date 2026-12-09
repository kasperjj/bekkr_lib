/*
 * bk_random_lfo — see include/bekkr/random_lfo.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Consolidates the original slfo (beat-division steps: S&H, wander,
 * rise, fall) and slfo-slow (the same on a minutes timescale), and
 * takes the glide of sh-slow (one-pole, time constant 0.4 × glide × the
 * step period). S&H and wander become one walk with a `change` amount
 * (change 1 is exactly uniform S&H, small change is wander); the
 * deterministic rise / fall staircases are left out (an lfo saw does
 * that job). Added: smooth (interpolated) mode, free Hz rate, note
 * retrigger, seeding. Output is bipolar.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "modsource_common.h"
#include "bekkr/random_lfo.h"

static const char *const k_modes[] = { "Stepped", "Smooth" };
static const char *const k_sync[] = BK_MOD_SYNC_LABELS("Off");

static const bk_param_info k_params[BK_RANDOM_LFO_NUM_PARAMS] = {
    { "mode", "Mode", "",
      "Stepped holds each random value until the next (sample & hold); "
      "smooth curves from one value to the next.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_modes },
    { "rate", "Rate", "Hz",
      "New values per second when free-running (per minute in slow mode). "
      "Ignored when synced.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 100.0f, 2.0f, 0, NULL },
    { "slow", "Slow", "",
      "Slow mode: rate counts new values per minute instead of per second, "
      "for changes every few minutes to hours.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "sync", "Sync", "",
      "Lock the steps to the tempo, from one per 16 bars to one per 1/32 "
      "note. Off runs freely at rate.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(BK_MOD_NUM_SYNC - 1), 0.0f,
      BK_MOD_NUM_SYNC, k_sync },
    { "tempo", "Tempo", "BPM",
      "Tempo the synced steps follow. Use bk_random_lfo_sync to follow a "
      "host transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
    { "change", "Change", "",
      "How far each new value may move: 1 jumps anywhere (classic sample "
      "& hold), 0.1 takes small steps from the last value, a slow random "
      "wander.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "glide", "Glide", "",
      "Stepped mode: slide into each new value instead of jumping, as a "
      "share of the step time. 0 is crisp steps, 1 rounds them into "
      "swells.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "retrigger", "Retrigger", "",
      "Draw a new value on every note and restart the cycle from there.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_random_lfo *r) {
    double sr = r->sample_rate;
    r->beat_inc = (double)r->params[BK_RANDOM_LFO_TEMPO] / 60.0 / sr;
    r->cycle_beats = bk_mod_sync_beats((int)r->params[BK_RANDOM_LFO_SYNC]);
    if (r->cycle_beats > 0.0) {
        r->inc = r->beat_inc / r->cycle_beats;
    } else {
        double hz = r->params[BK_RANDOM_LFO_RATE];
        if (r->params[BK_RANDOM_LFO_SLOW] != 0.0f) hz /= 60.0;
        r->inc = hz / sr;
    }
    if (r->inc > 0.5) r->inc = 0.5;
    double glide = r->params[BK_RANDOM_LFO_GLIDE];
    if (glide <= 0.0) {
        r->glide_coef = 1.0;
    } else {
        double tau_samples = 0.4 * glide / r->inc;
        r->glide_coef = 1.0 - exp(-1.0 / tau_samples);
    }
}

/* Next value of the walk: a uniform step of at most ±2·change, folded
 * back into -1 .. 1. With change = 1 the step spans exactly one fold
 * period, so the result is uniform and independent of `from`. */
static double draw(bk_random_lfo *r, double from) {
    double change = r->params[BK_RANDOM_LFO_CHANGE];
    double x = from + 2.0 * change * dsp_rng_bipolar(&r->rng);
    double t = bk_mod_frac((x + 1.0) / 4.0) * 4.0;   /* 0 .. 4 */
    return t < 2.0 ? t - 1.0 : 3.0 - t;
}

bk_status bk_random_lfo_init(bk_random_lfo *r, float sample_rate) {
    if (!r || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(r, 0, sizeof(*r));
    r->sample_rate = sample_rate;
    for (int i = 0; i < BK_RANDOM_LFO_NUM_PARAMS; i++) r->params[i] = k_params[i].def;
    r->seed = dsp_rng_seed(0);
    update_derived(r);
    bk_random_lfo_reset(r);
    return BK_OK;
}

void bk_random_lfo_reset(bk_random_lfo *r) {
    r->rng = r->seed;
    r->beat = 0.0;
    r->phase = 0.0;
    r->prev = dsp_rng_bipolar(&r->rng);
    r->next = draw(r, r->prev);
    r->held = r->prev;
}

void bk_random_lfo_seed(bk_random_lfo *r, uint32_t seed) {
    r->seed = dsp_rng_seed(seed);
    r->rng = r->seed;
}

void bk_random_lfo_set_param(bk_random_lfo *r, int param, float value) {
    if (param < 0 || param >= BK_RANDOM_LFO_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == r->params[param]) return;
    r->params[param] = v;
    update_derived(r);
}

float bk_random_lfo_get_param(const bk_random_lfo *r, int param) {
    if (param < 0 || param >= BK_RANDOM_LFO_NUM_PARAMS) return 0.0f;
    return r->params[param];
}

void bk_random_lfo_sync(bk_random_lfo *r, double beat) {
    bk_mod_clock_sync(&r->beat, &r->phase, beat, r->cycle_beats);
}

static double smooth_value(const bk_random_lfo *r) {
    double t = r->phase;
    return r->prev + (r->next - r->prev) * t * t * (3.0 - 2.0 * t);
}

void bk_random_lfo_retrigger(bk_random_lfo *r) {
    /* Smooth mode sets off from where it is, so it does not jump. */
    double from = ((int)r->params[BK_RANDOM_LFO_MODE] == BK_RANDOM_LFO_SMOOTH)
                      ? smooth_value(r) : draw(r, r->prev);
    r->prev = from;
    r->next = draw(r, from);
    r->beat = 0.0;
    r->phase = 0.0;
}

float bk_random_lfo_tick(bk_random_lfo *r) {
    double out;
    if ((int)r->params[BK_RANDOM_LFO_MODE] == BK_RANDOM_LFO_SMOOTH) {
        out = smooth_value(r);
        r->held = out;   /* switching back to stepped glides from here */
    } else {
        r->held += (r->prev - r->held) * r->glide_coef;
        out = r->held;
    }
    if (bk_mod_clock_tick(&r->beat, &r->phase, r->inc, r->beat_inc, r->cycle_beats)) {
        r->prev = r->next;
        r->next = draw(r, r->prev);
    }
    return (float)out;
}

void bk_random_lfo_process(bk_random_lfo *r, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_random_lfo_tick(r);
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "The random value, -1 .. 1.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_random_lfo_init((bk_random_lfo *)u, sr);
}
static void  g_reset(void *u) { bk_random_lfo_reset((bk_random_lfo *)u); }
static void  g_set(void *u, int p, float v) { bk_random_lfo_set_param((bk_random_lfo *)u, p, v); }
static float g_get(const void *u, int p) { return bk_random_lfo_get_param((const bk_random_lfo *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_random_lfo_process((bk_random_lfo *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz; (void)vel;
    bk_random_lfo *r = (bk_random_lfo *)u;
    if (r->params[BK_RANDOM_LFO_RETRIGGER] != 0.0f) bk_random_lfo_retrigger(r);
}
static void  g_seed(void *u, uint32_t s) { bk_random_lfo_seed((bk_random_lfo *)u, s); }

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_random_lfo *x = (bk_random_lfo *)u;
    if (t->tempo > 0.0) bk_random_lfo_set_param(x, BK_RANDOM_LFO_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_random_lfo_sync(x, t->beat);
}

const bk_unit_class bk_random_lfo_class = {
    .id = "random_lfo",
    .name = "Random LFO",
    .category = "control",
    .description = "Random modulation, one new value per cycle: stepped sample & hold "
        "(with optional glide) or smoothly curving between values. Change sets "
        "jump-anywhere versus a slow random wander. Free-running from one value per "
        "100 minutes to 100 per second, or tempo-synced to the beat grid.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .outputs = k_outputs,
    .num_params = BK_RANDOM_LFO_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_random_lfo),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
    .note_on = g_note_on,
    .seed = g_seed,
};
