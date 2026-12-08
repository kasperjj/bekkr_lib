/*
 * bk_supersaw — see include/bekkr/supersaw.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: detune d → d · 0.75
 * cents at the outer voices (d · 0.25 cents per step); mix m → m / 100.
 * The original's 0..9 slew steps map to glide time constants
 * 0.01 · 50^((step − 1) / 8) s.
 */
#include <string.h>

#include "voices_shared.h"
#include "bekkr/supersaw.h"

static const int    k_offsets[BK_SUPERSAW_VOICES] = { -3, -2, -1, 0, 1, 2, 3 };
static const double k_levels[BK_SUPERSAW_VOICES]  = { 0.5, 0.6, 0.8, 1.0, 0.8, 0.6, 0.5 };
/* Evenly spaced start phases so the stack is decorrelated at once. */
static const double k_init_phase[BK_SUPERSAW_VOICES] = {
    0.0, 0.1428, 0.2857, 0.4286, 0.5714, 0.7143, 0.8571,
};

static const bk_param_info k_params[BK_SUPERSAW_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch of the centre voice. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "detune", "Detune", "cents",
      "Spread of the side voices: how far the outermost pair sits from "
      "the centre. 0 is unison; around 25 is the classic lush stack; 75 "
      "is wide and seasick.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 75.0f, 26.25f, 0, NULL },
    { "mix", "Mix", "",
      "Level of the six side voices against the centre. 0 is one clean "
      "saw, 1 the full ensemble.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant for frequency changes. 0 jumps instantly.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend of the whole stack. Modulate it for vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_supersaw *s) {
    s->glide_coef = bkv_glide_coef(s->params[BK_SUPERSAW_GLIDE], s->sample_rate);
    double step = (double)s->params[BK_SUPERSAW_DETUNE] / 3.0;
    double mix = s->params[BK_SUPERSAW_MIX];
    for (int v = 0; v < BK_SUPERSAW_VOICES; v++) {
        s->voice_mult[v] = pow(2.0, (double)k_offsets[v] * step / 1200.0);
        s->voice_level[v] = (k_offsets[v] == 0) ? 1.0 : k_levels[v] * mix;
    }
    s->bend_mult = bkv_semitones(s->params[BK_SUPERSAW_BEND]);
}

bk_status bk_supersaw_init(bk_supersaw *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_SUPERSAW_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s);
    bk_supersaw_reset(s);
    return BK_OK;
}

void bk_supersaw_reset(bk_supersaw *s) {
    for (int v = 0; v < BK_SUPERSAW_VOICES; v++) s->phase[v] = k_init_phase[v];
    s->freq = s->params[BK_SUPERSAW_FREQUENCY];
}

void bk_supersaw_set_param(bk_supersaw *s, int param, float value) {
    if (param < 0 || param >= BK_SUPERSAW_NUM_PARAMS) return;
    s->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(s);
}

float bk_supersaw_get_param(const bk_supersaw *s, int param) {
    if (param < 0 || param >= BK_SUPERSAW_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_supersaw_note_on(bk_supersaw *s, float frequency, float velocity) {
    (void)velocity;
    bk_supersaw_set_param(s, BK_SUPERSAW_FREQUENCY, frequency);
}

float bk_supersaw_tick(bk_supersaw *s) {
    s->freq = bkv_glide(s->freq, s->params[BK_SUPERSAW_FREQUENCY], s->glide_coef);

    double sum = 0.0;
    for (int v = 0; v < BK_SUPERSAW_VOICES; v++) {
        /* Original quirk, kept for parity: a phase sitting at exactly 0
         * is re-seeded to its start offset. */
        if (s->phase[v] == 0.0) s->phase[v] = k_init_phase[v];
        double dt = s->freq * s->voice_mult[v] * s->bend_mult / s->sample_rate;
        if (dt > 0.5) dt = 0.5;
        double phase = s->phase[v];
        double x = 2.0 * phase - 1.0 - bk_polyblep(phase, dt);
        sum += x * s->voice_level[v];
        phase += dt;
        if (phase >= 1.0) phase -= 1.0;
        s->phase[v] = phase;
    }
    /* Full mix sums to roughly 4.8 at the peaks; 1/4 lands near ±1. */
    return (float)(sum * 0.25);
}

void bk_supersaw_process(bk_supersaw *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_supersaw_tick(s);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    (void)mem; (void)size;
    return bk_supersaw_init((bk_supersaw *)u, sr);
}
static void  g_reset(void *u) { bk_supersaw_reset((bk_supersaw *)u); }
static void  g_set(void *u, int p, float v) { bk_supersaw_set_param((bk_supersaw *)u, p, v); }
static float g_get(const void *u, int p) { return bk_supersaw_get_param((const bk_supersaw *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_supersaw_process((bk_supersaw *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    bk_supersaw_note_on((bk_supersaw *)u, hz, vel);
}

const bk_unit_class bk_supersaw_class = {
    .id = "supersaw",
    .name = "Supersaw",
    .category = "oscillator",
    .description = "Seven detuned anti-aliased saws stacked into one huge, shimmering "
        "voice. Detune sets the spread, mix fades the side voices in from a single "
        "saw to the full ensemble.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_SUPERSAW_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_supersaw),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
