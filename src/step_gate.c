/*
 * bk_step_gate — see include/bekkr/step_gate.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original controls: `shape` 0..100 was a fade
 * time of 0.5 + shape·0.795 ms, now `fade` in seconds (default 0 →
 * 0.5 ms). The original read a shared transport beat updated once per
 * control frame and closed the gate whenever the transport was stopped;
 * here the beat advances every sample at the new `tempo` param and the
 * gate always runs.
 */
#include <string.h>

#include "internal.h"
#include "dsp_tempo.h"
#include "bekkr/step_gate.h"

static const char *const k_division_choices[] = DSP_DIVISION_LABELS;

#define STEP_PARAM(n, on) \
    { "step" #n, "Step " #n, "", \
      "Whether step " #n " lets the sound through (1) or mutes it (0).", \
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, on, 0, NULL }

static const bk_param_info k_params[BK_STEP_GATE_NUM_PARAMS] = {
    STEP_PARAM(1, 1.0f), STEP_PARAM(2, 0.0f), STEP_PARAM(3, 1.0f), STEP_PARAM(4, 0.0f),
    STEP_PARAM(5, 1.0f), STEP_PARAM(6, 0.0f), STEP_PARAM(7, 1.0f), STEP_PARAM(8, 0.0f),
    { "length", "Length", "steps",
      "How many of the eight steps the pattern uses before it repeats. Odd "
      "lengths drift against the bar for polyrhythms.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 8.0f, 8.0f, 0, NULL },
    { "division", "Division", "",
      "Length of each step, from a whole bar down to a sixteenth.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 9.0f, 8.0f, DSP_NUM_DIVISIONS,
      k_division_choices },
    { "fade", "Fade", "s",
      "Edge softness: short gives a hard, clicky chop; long turns the "
      "pattern into a smooth tremolo.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0005f, 0.08f, 0.0005f, 0, NULL },
    { "tempo", "Tempo", "BPM",
      "Tempo the steps lock to. Use bk_step_gate_sync to follow a host "
      "transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
};

static void update_derived(bk_step_gate *g, int param) {
    g->step_beats = dsp_division_beats((int)g->params[BK_STEP_GATE_DIVISION]);
    g->beat_inc = (double)g->params[BK_STEP_GATE_TEMPO] / 60.0 / g->sample_rate;
    if (param < 0 || param == BK_STEP_GATE_FADE)
        g->coef = bk_onepole_tau((double)g->params[BK_STEP_GATE_FADE], g->sample_rate);
    g->length = (int)g->params[BK_STEP_GATE_LENGTH];
}

bk_status bk_step_gate_init(bk_step_gate *g, float sample_rate) {
    if (!g || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    for (int i = 0; i < BK_STEP_GATE_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    update_derived(g, -1);
    return BK_OK;
}

void bk_step_gate_reset(bk_step_gate *g) {
    g->beat = 0.0;
    g->env = 0.0;
}

void bk_step_gate_set_param(bk_step_gate *g, int param, float value) {
    if (param < 0 || param >= BK_STEP_GATE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == g->params[param]) return;
    g->params[param] = v;
    update_derived(g, param);
}

float bk_step_gate_get_param(const bk_step_gate *g, int param) {
    if (param < 0 || param >= BK_STEP_GATE_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

void bk_step_gate_sync(bk_step_gate *g, double beat) {
    if (beat == beat) g->beat = beat;   /* ignore NaN */
}

float bk_step_gate_tick(bk_step_gate *g, float input) {
    double total = g->beat / g->step_beats;
    g->beat += g->beat_inc;
    int step = ((int)floor(total)) % g->length;
    if (step < 0) step += g->length;

    double target = (g->params[BK_STEP_GATE_STEP1 + step] >= 0.5f) ? 1.0 : 0.0;
    g->env += g->coef * (target - g->env);
    return (float)((double)input * g->env);
}

void bk_step_gate_process(bk_step_gate *g, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_step_gate_tick(g, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_step_gate_init((bk_step_gate *)u, sr);
}
static void  g_reset(void *u) { bk_step_gate_reset((bk_step_gate *)u); }
static void  g_set(void *u, int p, float v) { bk_step_gate_set_param((bk_step_gate *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_step_gate_get_param((const bk_step_gate *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_step_gate_process((bk_step_gate *)u, in[0], out[0], n);
}

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_step_gate *x = (bk_step_gate *)u;
    if (t->tempo > 0.0) bk_step_gate_set_param(x, BK_STEP_GATE_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_step_gate_sync(x, t->beat);
}

const bk_unit_class bk_step_gate_class = {
    .id = "step_gate",
    .name = "Step Gate",
    .category = "dynamics",
    .description = "Tempo-locked 8-step gate that chops a sustained sound into a rhythm, "
        "from hard clicky chops to soft tremolo-like fades.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_STEP_GATE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_step_gate),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .transport = g_transport,
};
