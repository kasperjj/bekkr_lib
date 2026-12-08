/*
 * bk_additive — see include/bekkr/additive.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original knobs: the signed tilt t (−100..100)
 * set the amplitude exponent e piecewise (t ≤ 0: e = −3 + 0.02·(t+100);
 * t > 0: e = −1 + 0.01·t). Here tilt is the resulting slope in dB per
 * octave, 20·log10(2)·e ≈ 6.02·e, so the original's default (e = −1)
 * is −6.02 dB/oct and the ends are −18.06 and 0. Evenness → /100.
 * Amplitudes are stored as float, as in the original. The original's
 * 0.3 headroom scale is dropped: the normalised sum already peaks
 * within about ±1.
 */
#include <string.h>

#include "voice_common.h"
#include "bekkr/additive.h"

#define DB_PER_OCTAVE 6.020599913279624   /* 20·log10(2) */

static const bk_param_info k_params[BK_ADDITIVE_NUM_PARAMS] = {
    { "frequency", "Frequency", "Hz",
      "Pitch of the fundamental. Use bk_note_to_hz() for MIDI notes.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 1.0f, 20000.0f, 440.0f, 0, NULL },
    { "count", "Count", "",
      "How many harmonics sound. 1 is a pure sine; more is brighter.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 16.0f, 8.0f, 0, NULL },
    { "tilt", "Tilt", "dB/oct",
      "Spectral slope. -18 is mellow and fundamental-heavy, -6 is "
      "saw-like, 0 is flat and buzzy.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -18.0618f, 0.0f, -6.0206f, 0, NULL },
    { "evenness", "Evenness", "",
      "Level of the even harmonics. 0 is odd-only (hollow, square or "
      "clarinet-like), 1 the full series (saw or organ-like).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones. Modulate it for vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_additive *a, int param) {
    const int all = param < 0;
    if (all || param == BK_ADDITIVE_COUNT || param == BK_ADDITIVE_TILT ||
        param == BK_ADDITIVE_EVENNESS) {
        int count = (int)a->params[BK_ADDITIVE_COUNT];
        double exponent = (double)a->params[BK_ADDITIVE_TILT] / DB_PER_OCTAVE;
        double evenness = a->params[BK_ADDITIVE_EVENNESS];
        double sum = 0.0;
        memset(a->amps, 0, sizeof(a->amps));
        for (int k = 1; k <= count; k++) {
            double amp = pow((double)k, exponent);
            if (k % 2 == 0) amp *= evenness;
            a->amps[k - 1] = (float)amp;
            sum += amp;
        }
        if (sum > 1e-6) {
            float inv = (float)(1.0 / sum);
            for (int k = 0; k < count; k++) a->amps[k] *= inv;
        }
        a->count = count;
    }
    if (all || param == BK_ADDITIVE_BEND)
        a->bend_mult = voice_semitones(a->params[BK_ADDITIVE_BEND]);
}

bk_status bk_additive_init(bk_additive *a, float sample_rate) {
    if (!a || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(a, 0, sizeof(*a));
    a->sample_rate = sample_rate;
    for (int i = 0; i < BK_ADDITIVE_NUM_PARAMS; i++) a->params[i] = k_params[i].def;
    update_derived(a, -1);
    bk_additive_reset(a);
    return BK_OK;
}

void bk_additive_reset(bk_additive *a) {
    a->phase = 0.0;
}

void bk_additive_set_param(bk_additive *a, int param, float value) {
    if (param < 0 || param >= BK_ADDITIVE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == a->params[param]) return;
    a->params[param] = v;
    update_derived(a, param);
}

float bk_additive_get_param(const bk_additive *a, int param) {
    if (param < 0 || param >= BK_ADDITIVE_NUM_PARAMS) return 0.0f;
    return a->params[param];
}

void bk_additive_note_on(bk_additive *a, float frequency, float velocity) {
    (void)velocity;
    bk_additive_set_param(a, BK_ADDITIVE_FREQUENCY, frequency);
}

float bk_additive_tick(bk_additive *a) {
    double freq = (double)a->params[BK_ADDITIVE_FREQUENCY] * a->bend_mult;
    double phase = a->phase;
    double dt = freq / a->sample_rate;
    double nyquist = a->sample_rate * 0.5;

    double x = 0.0;
    for (int k = 1; k <= a->count; k++) {
        double hf = freq * (double)k;
        if (hf >= nyquist) break;
        /* Taper the top 10 % so harmonics fade rather than pop as bend
         * sweeps them across Nyquist. */
        double atten = (nyquist - hf) / (nyquist * 0.1);
        if (atten > 1.0) atten = 1.0;
        x += (double)a->amps[k - 1] * atten * sin(BK_TWO_PI * (double)k * phase);
    }

    phase += dt;
    if (phase >= 1.0) phase -= floor(phase);
    a->phase = phase;
    return (float)x;
}

void bk_additive_process(bk_additive *a, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_additive_tick(a);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_additive_init((bk_additive *)u, sr);
}
static void  g_reset(void *u) { bk_additive_reset((bk_additive *)u); }
static void  g_set(void *u, int p, float v) { bk_additive_set_param((bk_additive *)u, p, v); }
static float g_get(const void *u, int p) { return bk_additive_get_param((const bk_additive *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_additive_process((bk_additive *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_additive_note_on((bk_additive *)u, hz, vel); }

const bk_unit_class bk_additive_class = {
    .id = "additive",
    .name = "Additive Oscillator",
    .category = "oscillator",
    .description = "Up to 16 sine harmonics with adjustable spectral slope and "
        "even-harmonic level: from pure sine through hollow clarinet-like tones "
        "to bright saw and organ timbres.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_ADDITIVE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_additive),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
};
