/*
 * bk_tides — see include/bekkr/tides.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * From the original tides: carrier sin(w − break·sin w), amplitude
 * 1 − variance/2 + variance/2 · sin(swell) with the swell 8× slower,
 * four buoys at 0.125 / 0.375 / 0.625 / 0.875 of a wavelength read at
 * (offset − phase) so the wave rolls from buoy 1 toward buoy 4,
 * beat-locked when steady and phase-integrated when the speed is
 * modulated. The original's speed was 1 .. 64 beats per cycle, updated
 * per video frame, with 0 .. 1 outputs; here the rate is in Hz or a
 * tempo division (via the shared phase-locked clock), outputs are
 * bipolar, and the buoy spacing is a param (spread).
 */
#include <string.h>

#include "internal.h"
#include "modsource_common.h"
#include "bekkr/tides.h"

#define SWELL_RATIO 8.0

static const char *const k_sync[] = BK_MOD_SYNC_LABELS("Off");

static const bk_param_info k_params[BK_TIDES_NUM_PARAMS] = {
    { "rate", "Rate", "Hz",
      "Waves per second when free-running: 0.1 is a slow ocean roll, 2 a "
      "choppy lake. Ignored when synced.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 10.0f, 0.25f, 0, NULL },
    { "sync", "Sync", "",
      "Lock the wave length to the tempo, from 16 bars down to a 1/32 "
      "note. Off runs freely at rate.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(BK_MOD_NUM_SYNC - 1), 0.0f,
      BK_MOD_NUM_SYNC, k_sync },
    { "tempo", "Tempo", "BPM",
      "Tempo the synced wave follows. Use bk_tides_sync to follow a host "
      "transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
    { "variance", "Variance", "",
      "Sets of bigger and smaller waves: a swell eight times slower than "
      "the wave scales its height between 1 − variance and 1.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "break", "Break", "",
      "Wave shape: 0 is a rounded rolling swell; higher values lean the "
      "crest forward like surf about to break: each buoy surges up fast "
      "and ebbs slowly.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "spread", "Spread", "",
      "Distance between the buoys: 1 spaces them a quarter wave apart (a "
      "full cycle across the four), 0 makes them all move together.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_tides *t) {
    double sr = t->sample_rate;
    t->beat_inc = (double)t->params[BK_TIDES_TEMPO] / 60.0 / sr;
    t->cycle_beats = bk_mod_sync_beats((int)t->params[BK_TIDES_SYNC]);
    t->inc = (t->cycle_beats > 0.0) ? t->beat_inc / t->cycle_beats
                                    : (double)t->params[BK_TIDES_RATE] / sr;
    if (t->inc > 0.5) t->inc = 0.5;
}

bk_status bk_tides_init(bk_tides *t, float sample_rate) {
    if (!t || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(t, 0, sizeof(*t));
    t->sample_rate = sample_rate;
    for (int i = 0; i < BK_TIDES_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    update_derived(t);
    bk_tides_reset(t);
    return BK_OK;
}

void bk_tides_reset(bk_tides *t) {
    t->beat = t->phase = 0.0;
    t->swell_beat = t->swell_phase = 0.0;
}

void bk_tides_set_param(bk_tides *t, int param, float value) {
    if (param < 0 || param >= BK_TIDES_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == t->params[param]) return;
    t->params[param] = v;
    update_derived(t);
}

float bk_tides_get_param(const bk_tides *t, int param) {
    if (param < 0 || param >= BK_TIDES_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

void bk_tides_sync(bk_tides *t, double beat) {
    bk_mod_clock_sync(&t->beat, &t->phase, beat, t->cycle_beats);
    bk_mod_clock_sync(&t->swell_beat, &t->swell_phase, beat, t->cycle_beats * SWELL_RATIO);
}

void bk_tides_tick(bk_tides *t, float out[BK_TIDES_NUM_OUTPUTS]) {
    double variance = t->params[BK_TIDES_VARIANCE];
    double skew = t->params[BK_TIDES_BREAK];
    double spread = t->params[BK_TIDES_SPREAD];
    double amp = 1.0 - 0.5 * variance + 0.5 * variance * sin(BK_TWO_PI * t->swell_phase);
    for (int k = 0; k < BK_TIDES_NUM_OUTPUTS; k++) {
        double offset = 0.5 + ((double)k - 1.5) * 0.25 * spread;
        double w = BK_TWO_PI * bk_mod_frac(offset - t->phase);
        out[k] = (float)(amp * sin(w - skew * sin(w)));
    }
    bk_mod_clock_tick(&t->beat, &t->phase, t->inc, t->beat_inc, t->cycle_beats);
    bk_mod_clock_tick(&t->swell_beat, &t->swell_phase, t->inc / SWELL_RATIO,
                      t->beat_inc, t->cycle_beats * SWELL_RATIO);
}

void bk_tides_process(bk_tides *t, float *const out[BK_TIDES_NUM_OUTPUTS], int frames) {
    for (int i = 0; i < frames; i++) {
        float o[BK_TIDES_NUM_OUTPUTS];
        bk_tides_tick(t, o);
        for (int k = 0; k < BK_TIDES_NUM_OUTPUTS; k++)
            if (out[k]) out[k][i] = o[k];
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[BK_TIDES_NUM_OUTPUTS] = {
    { "buoy_1", "Buoy 1", "", "Height at the first buoy, -1 .. 1; the wave reaches it first.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "buoy_2", "Buoy 2", "", "Height at the second buoy, -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "buoy_3", "Buoy 3", "", "Height at the third buoy, -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "buoy_4", "Buoy 4", "", "Height at the fourth buoy, -1 .. 1; the wave reaches it last.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_tides_init((bk_tides *)u, sr);
}
static void  g_reset(void *u) { bk_tides_reset((bk_tides *)u); }
static void  g_set(void *u, int p, float v) { bk_tides_set_param((bk_tides *)u, p, v); }
static float g_get(const void *u, int p) { return bk_tides_get_param((const bk_tides *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_tides_process((bk_tides *)u, out, n);
}

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_tides *x = (bk_tides *)u;
    if (t->tempo > 0.0) bk_tides_set_param(x, BK_TIDES_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_tides_sync(x, t->beat);
}

const bk_unit_class bk_tides_class = {
    .id = "tides",
    .name = "Tides",
    .category = "control",
    .description = "Four-output wave LFO: a rolling wave passes four buoys, each output "
        "one buoy's height, so motion travels across four params in a chase. Break "
        "leans the crest from rolling to breaking, variance adds sets of bigger and "
        "smaller waves, spread sets the buoy spacing. Free-running or tempo-synced.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = BK_TIDES_NUM_OUTPUTS,
    .outputs = k_outputs,
    .num_params = BK_TIDES_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_tides),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
};
