/*
 * bk_sub_osc — see include/bekkr/sub_osc.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: shape and gain → /100;
 * glide g (1..100) → time constant 0.005 · 200^(g / 100) s, 0 = snap.
 * The original always played one octave below the note; `octave`
 * defaults to −1 to match.
 *
 * Deliberate deviation: after reset the original's current frequency is
 * 0 Hz, so with glide on the very first note swooped up from DC. Here
 * the first note after reset starts at its pitch; later notes glide as
 * before. The original's 0.7 headroom scale is dropped, so the output
 * peaks at ±level.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/sub_osc.h"

static const bk_param_info k_params[BK_SUB_OSC_NUM_PARAMS] = {
    { "shape", "Shape", "",
      "Morph from a pure sine (0, deep and clean) to a square (1, growly "
      "and audible on small speakers).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "glide", "Glide", "s",
      "Portamento time constant between notes. 0 jumps instantly.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "level", "Level", "",
      "Output level.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.8f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones. Modulate it for vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
    { "octave", "Octave", "",
      "Octaves between the incoming note and what sounds. -1 doubles a "
      "bass line an octave down; 0 plays in unison.",
      BK_PARAM_INT, BK_CURVE_LINEAR, -3.0f, 3.0f, -1.0f, 0, NULL },
};

static void update_target(bk_sub_osc *s) {
    s->target = (s->note_freq > 0.0)
        ? s->note_freq * pow(2.0, (double)s->params[BK_SUB_OSC_OCTAVE]) : 0.0;
}

static void update_derived(bk_sub_osc *s, int param) {
    const int all = param < 0;
    if (all || param == BK_SUB_OSC_GLIDE)
        s->glide_coef = voice_glide_coef(s->params[BK_SUB_OSC_GLIDE], s->sample_rate);
    if (all || param == BK_SUB_OSC_BEND)
        s->bend_mult = voice_semitones(s->params[BK_SUB_OSC_BEND]);
    if (all) {
        /* Envelope coefficients voiced at 44.1 kHz. */
        s->atk_coef = bk_onepole_rescale(0.005, s->sample_rate);
        s->rel_coef = bk_onepole_rescale(0.0005, s->sample_rate);
    }
    if (all || param == BK_SUB_OSC_OCTAVE) update_target(s);
}

bk_status bk_sub_osc_init(bk_sub_osc *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_SUB_OSC_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_sub_osc_reset(s);
    return BK_OK;
}

void bk_sub_osc_reset(bk_sub_osc *s) {
    s->note_freq = 0.0;
    s->target = 0.0;
    s->freq = 0.0;
    s->phase = 0.0;
    s->env = 0.0;
    s->env_target = 0.0;
}

void bk_sub_osc_set_param(bk_sub_osc *s, int param, float value) {
    if (param < 0 || param >= BK_SUB_OSC_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_sub_osc_get_param(const bk_sub_osc *s, int param) {
    if (param < 0 || param >= BK_SUB_OSC_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_sub_osc_note_on(bk_sub_osc *s, float frequency, float velocity) {
    (void)velocity;
    if (!(frequency > 0.0f)) return;
    int first = (s->target <= 0.0);
    s->note_freq = frequency;
    update_target(s);
    if (first) s->freq = s->target;
    s->env_target = 1.0;
}

void bk_sub_osc_note_off(bk_sub_osc *s) {
    s->env_target = 0.0;
}

float bk_sub_osc_tick(bk_sub_osc *s) {
    s->freq = voice_glide(s->freq, s->target, s->glide_coef);
    if (s->freq < 1.0 && s->env < 0.0001) return 0.0f;

    double diff = s->env_target - s->env;
    s->env += diff * ((diff > 0.0) ? s->atk_coef : s->rel_coef);
    if (s->env < 0.0001) return 0.0f;

    double phase = s->phase;
    double dt = s->freq * s->bend_mult / s->sample_rate;
    if (dt > 0.5) dt = 0.5;
    double sine = sin(BK_TWO_PI * phase);
    double p2 = phase + 0.5;
    if (p2 >= 1.0) p2 -= 1.0;
    double square = (phase < 0.5) ? 1.0 : -1.0;
    square += bk_polyblep(phase, dt);
    square -= bk_polyblep(p2, dt);
    double shape = s->params[BK_SUB_OSC_SHAPE];
    double x = sine * (1.0 - shape) + square * shape;

    phase += dt;
    if (phase >= 1.0) phase -= 1.0;
    s->phase = phase;

    return (float)(x * s->env * (double)s->params[BK_SUB_OSC_LEVEL]);
}

void bk_sub_osc_process(bk_sub_osc *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_sub_osc_tick(s);
}

int bk_sub_osc_active(const bk_sub_osc *s) {
    return s->env_target > 0.0 || s->env >= 0.0001;
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_sub_osc_init((bk_sub_osc *)u, sr);
}
static void  g_reset(void *u) { bk_sub_osc_reset((bk_sub_osc *)u); }
static void  g_set(void *u, int p, float v) { bk_sub_osc_set_param((bk_sub_osc *)u, p, v); }
static float g_get(const void *u, int p) { return bk_sub_osc_get_param((const bk_sub_osc *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_sub_osc_process((bk_sub_osc *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_sub_osc_note_on((bk_sub_osc *)u, hz, vel); }
/* Note contract: release only for the note now playing, so a legato
 * note_on(new) followed by note_off(old) keeps sounding. */
static void  g_note_off(void *u, float hz) {
    bk_sub_osc *s = (bk_sub_osc *)u;
    if (bk_same_note(hz, s->note_freq)) bk_sub_osc_note_off(s);
}

static int   g_active(const void *u) { return bk_sub_osc_active((const bk_sub_osc *)u); }

const bk_unit_class bk_sub_osc_class = {
    .id = "sub_osc",
    .name = "Sub Oscillator",
    .category = "oscillator",
    .description = "Sub-bass voice that plays incoming notes an octave down, morphing "
        "from sine to square, with its own click-free envelope. Drop it under a "
        "bass line for weight.",
    .references = "V. Valimaki and A. Huovilainen, \"Antialiasing oscillators in "
        "subtractive synthesis\", IEEE Signal Processing Magazine 24(2), 2007.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_SUB_OSC_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_sub_osc),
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
