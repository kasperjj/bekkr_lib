/*
 * bk_comb_resonator — see include/bekkr/comb_resonator.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original controls:
 *   frequency = the last MIDI note's frequency (440 Hz before any note)
 *   tune      = semitones, unchanged (−24..24)
 *   decay     = p/100, loop gain 0.5 + 0.49 · decay
 *   damping   = p/100, loop lowpass coefficient 1 − 0.95 · damping at
 *               44.1 kHz (rescaled for other rates)
 *   mix       = p/100
 * The buffer is 2048 samples at 44.1 kHz (scaled with the rate) and the
 * delay is clamped to buffer − 2, so the lowest pitch actually reached
 * is ~21.5 Hz, as in the original.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/comb_resonator.h"

#define BUF_LEN_REF 2048

static const bk_param_info k_params[BK_COMB_RESONATOR_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Base pitch of the ring. note_on sets it; use bk_note_to_hz() for "
      "MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 8.0f, 12544.0f, 440.0f, 0, NULL },
    { "tune", "Tune", "st",
      "Offset from the base pitch in semitones, e.g. 12 rings an octave "
      "above the played note.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "decay", "Decay", "",
      "Ring length, from a short pitched knock to a long sustained drone.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "damping", "Damping", "",
      "Darkens the ring as it decays, like a plucked string. 0 is bright "
      "and metallic.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is the ring only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
};

static void update_derived(bk_comb_resonator *c, int param) {
    const int all = param < 0;
    if (all || param == BK_COMB_RESONATOR_FREQUENCY || param == BK_COMB_RESONATOR_TUNE) {
        double freq = (double)c->params[BK_COMB_RESONATOR_FREQUENCY]
                    * pow(2.0, (double)c->params[BK_COMB_RESONATOR_TUNE] / 12.0);
        if (freq < 20.0) freq = 20.0;
        if (freq > 4000.0) freq = 4000.0;
        double d = c->sample_rate / freq;
        if (d < 2.0) d = 2.0;
        if (d >= (double)(c->len - 1)) d = (double)(c->len - 2);
        c->delay = d;
    }
    if (all || param == BK_COMB_RESONATOR_DAMPING)
        c->lp_coef = bk_onepole_rescale(
            1.0 - (double)c->params[BK_COMB_RESONATOR_DAMPING] * 0.95, c->sample_rate);
    if (all || param == BK_COMB_RESONATOR_DECAY)
        c->feedback = 0.5 + (double)c->params[BK_COMB_RESONATOR_DECAY] * 0.49;
}

size_t bk_comb_resonator_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_comb_resonator_init(bk_comb_resonator *c, float sample_rate,
                                 void *memory, size_t memory_size) {
    if (!c || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_comb_resonator_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    c->buf = (float *)memory;
    c->len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_COMB_RESONATOR_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_derived(c, -1);
    bk_comb_resonator_reset(c);
    return BK_OK;
}

void bk_comb_resonator_reset(bk_comb_resonator *c) {
    memset(c->buf, 0, (size_t)c->len * sizeof(float));
    c->pos = 0;
    c->lp = 0.0;
}

void bk_comb_resonator_set_param(bk_comb_resonator *c, int param, float value) {
    if (param < 0 || param >= BK_COMB_RESONATOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    update_derived(c, param);
}

float bk_comb_resonator_get_param(const bk_comb_resonator *c, int param) {
    if (param < 0 || param >= BK_COMB_RESONATOR_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

float bk_comb_resonator_tick(bk_comb_resonator *c, float input) {
    double rpos = (double)c->pos - c->delay;
    while (rpos < 0.0) rpos += (double)c->len;
    double delayed = bk_ring_hermite(c->buf, c->len, rpos);

    c->lp += c->lp_coef * (delayed - c->lp);
    double damped = c->lp;
    /* tanh keeps the loop bounded even at long decay and no damping. */
    double fb = tanh(damped * c->feedback);

    c->buf[c->pos] = (float)((double)input + fb);
    if (++c->pos >= c->len) c->pos = 0;

    double mix = c->params[BK_COMB_RESONATOR_MIX];
    return (float)((double)input * (1.0 - mix) + damped * mix);
}

void bk_comb_resonator_process(bk_comb_resonator *c, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_comb_resonator_tick(c, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_comb_resonator_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_comb_resonator_init((bk_comb_resonator *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_comb_resonator_reset((bk_comb_resonator *)u); }
static void  g_set(void *u, int p, float v) { bk_comb_resonator_set_param((bk_comb_resonator *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_comb_resonator_get_param((const bk_comb_resonator *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_comb_resonator_process((bk_comb_resonator *)u, in[0], out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)vel;
    bk_comb_resonator_set_param((bk_comb_resonator *)u, BK_COMB_RESONATOR_FREQUENCY, hz);
}

const bk_unit_class bk_comb_resonator_class = {
    .id = "comb_resonator",
    .name = "Comb Resonator",
    .category = "filter",
    .description = "Tuned comb that makes anything ring at a pitch: drums and noise turn "
        "into pitched tones and drones. Follows notes; tune, decay, damping and mix.",
    .references = "K. Karplus and A. Strong, \"Digital synthesis of plucked-string and drum "
        "timbres\", Computer Music Journal 7(2), 1983.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_COMB_RESONATOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_comb_resonator),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
