/*
 * bk_lowpass_gate — see include/bekkr/lowpass_gate.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls:
 *   mode      = 0 LP, 1 gate, 2 both (default 2)
 *   offset    = p/100
 *   decay     = 0.005 + 0.003 · p seconds (default 30 → 0.095 s). This
 *               is the fast time constant; the slow tail's time constant
 *               follows as 0.05 + 0.05 · p seconds.
 *   resonance = p/100, Q = 0.5 + 4.5 · resonance
 * The original always struck at full strength; trigger velocity 1
 * reproduces that, lower velocities strike proportionally softer.
 * The input bleed (−66 dB in "both", −60 dB in "gate") is kept; the
 * original silenced it while its transport was stopped.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/lowpass_gate.h"

static const char *const k_modes[] = { "filter", "gate", "both" };

static const bk_param_info k_params[BK_LOWPASS_GATE_NUM_PARAMS] = {
    { "mode", "Mode", "",
      "Filter only (brightness), gate only (volume), or both together: "
      "the classic plucked, organic response.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 2.0f, 3, k_modes },
    { "offset", "Offset", "",
      "How open the gate rests between strikes. 0 is fully closed.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "decay", "Decay", "s",
      "Tail length. Sets the fast time constant; the slow photocell tail "
      "lengthens with it (about 17× longer).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.005f, 0.305f, 0.095f, 0, NULL },
    { "resonance", "Resonance", "",
      "Adds a nasal edge to the filter.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_lowpass_gate *g, int param) {
    const int all = param < 0;
    double sr = g->sample_rate;
    if (all || param == BK_LOWPASS_GATE_DECAY) {
        double p = ((double)g->params[BK_LOWPASS_GATE_DECAY] - 0.005) / 0.003;
        g->fast_decay = bk_onepole_tau(0.005 + p * 0.003, sr);
        g->slow_decay = bk_onepole_tau(0.05 + p * 0.05, sr);
    }
    if (all) g->attack = bk_onepole_tau(0.0003, sr);
    g->q = 0.5 + (double)g->params[BK_LOWPASS_GATE_RESONANCE] * 4.5;
}

bk_status bk_lowpass_gate_init(bk_lowpass_gate *g, float sample_rate) {
    if (!g || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(g, 0, sizeof(*g));
    g->sample_rate = sample_rate;
    for (int i = 0; i < BK_LOWPASS_GATE_NUM_PARAMS; i++) g->params[i] = k_params[i].def;
    update_derived(g, -1);
    return BK_OK;
}

void bk_lowpass_gate_reset(bk_lowpass_gate *g) {
    g->cell = g->strike = g->tail = 0.0;
    g->lp = 0.0;
}

void bk_lowpass_gate_set_param(bk_lowpass_gate *g, int param, float value) {
    if (param < 0 || param >= BK_LOWPASS_GATE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == g->params[param]) return;
    g->params[param] = v;
    update_derived(g, param);
}

float bk_lowpass_gate_get_param(const bk_lowpass_gate *g, int param) {
    if (param < 0 || param >= BK_LOWPASS_GATE_NUM_PARAMS) return 0.0f;
    return g->params[param];
}

void bk_lowpass_gate_trigger(bk_lowpass_gate *g, float velocity) {
    double v = velocity;
    if (!(v > 0.0)) return;
    g->strike = v > 1.0 ? 1.0 : v;
}

static double gate_level(const bk_lowpass_gate *g) {
    double offset = g->params[BK_LOWPASS_GATE_OFFSET];
    double cell = g->cell * 0.7 + g->tail * 0.3;
    double level = offset + (1.0 - offset) * cell;
    return level > 1.0 ? 1.0 : level;
}

float bk_lowpass_gate_get_level(const bk_lowpass_gate *g) {
    return (float)gate_level(g);
}

float bk_lowpass_gate_tick(bk_lowpass_gate *g, float input) {
    /* Photocell: the strike charges the cell quickly, then everything
     * leaks away; a slower tail follows the cell for the long fade. */
    if (g->strike > g->cell) g->cell += (g->strike - g->cell) * g->attack;
    g->strike *= 1.0 - g->fast_decay;
    g->tail += (g->cell - g->tail) * g->slow_decay * 0.3;
    double level = gate_level(g);
    g->cell *= 1.0 - g->fast_decay * 0.5;

    double gain = level * level;
    double cutoff = 200.0 + level * level * 17800.0;
    double coef = bk_onepole_hz(cutoff, g->sample_rate);
    double q = g->q;
    double in = (double)input;
    double out;

    switch ((int)g->params[BK_LOWPASS_GATE_MODE]) {
    case BK_LOWPASS_GATE_FILTER:
        g->lp += coef * (tanh(in) - g->lp);
        /* Quirk kept from the original: "resonance" here is a level-
         * dependent boost of the filter output, not a true peak. */
        out = g->lp * (1.0 + (q - 0.5) * g->lp * 0.3);
        break;
    case BK_LOWPASS_GATE_GATE:
        out = in * gain + in * 0.001;
        break;
    case BK_LOWPASS_GATE_BOTH:
    default:
        g->lp += coef * (tanh(in * (1.0 + (q - 0.5) * 0.2)) - g->lp);
        out = g->lp * gain + in * 0.0005;
        break;
    }
    return (float)out;
}

void bk_lowpass_gate_process(bk_lowpass_gate *g, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_lowpass_gate_tick(g, in[i]);
}

int bk_lowpass_gate_active(const bk_lowpass_gate *g) {
    /* The envelope's share of the gate level (a pending strike charges
     * the cell). Gain goes as level², so 0.01 is -80 dB. */
    double cell = g->strike > g->cell ? g->strike : g->cell;
    return cell * 0.7 + g->tail * 0.3 >= 0.01;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_lowpass_gate_init((bk_lowpass_gate *)u, sr);
}
static void  g_reset(void *u) { bk_lowpass_gate_reset((bk_lowpass_gate *)u); }
static void  g_set(void *u, int p, float v) { bk_lowpass_gate_set_param((bk_lowpass_gate *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_lowpass_gate_get_param((const bk_lowpass_gate *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_lowpass_gate_process((bk_lowpass_gate *)u, in[0], out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz;
    bk_lowpass_gate_trigger((bk_lowpass_gate *)u, vel);
}

static int   g_active(const void *u) { return bk_lowpass_gate_active((const bk_lowpass_gate *)u); }

const bk_unit_class bk_lowpass_gate_class = {
    .id = "lowpass_gate",
    .name = "Low-Pass Gate",
    .category = "filter",
    .description = "Optical-style low-pass gate: each note strikes it open and it "
        "fades darker as it gets quieter, like a struck object. Turns a drone into "
        "plucked, organic notes with no envelope needed.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_LOWPASS_GATE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_lowpass_gate),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .active = g_active,
};
