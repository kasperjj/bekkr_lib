/*
 * bk_sample_hold — see include/bekkr/sample_hold.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Grew out of the original's slow sample & hold, which drew a random
 * 0 .. 1 value once per wall-clock cycle (1 minute .. 2 hours) with a
 * glide whose time constant was 0.4 × glide × cycle. That glide rule
 * and the very slow end of the rate range are kept; the input,
 * trigger/note clocks, tempo sync and bipolar output are new.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "dsp_tempo.h"
#include "bekkr/sample_hold.h"

#define NUM_SYNC (DSP_NUM_DIVISIONS + 3)

static const char *const k_sync_choices[NUM_SYNC] = {
    "Off", "4 bars", "2 bars",
    "1/1", "1/2.", "1/2", "1/4.", "1/4T", "1/4", "1/8.", "1/8T", "1/8", "1/16"
};
static const char *const k_clock_choices[] = { "Internal", "Trigger input", "Notes only" };
static const char *const k_source_choices[] = { "Input", "Random" };

static const bk_param_info k_params[BK_SAMPLE_HOLD_NUM_PARAMS] = {
    { "rate", "Rate", "Hz",
      "How often a new value is taken when sync is off: from several per "
      "second down to one every few hours for slow generative drift.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0001f, 100.0f, 2.0f, 0, NULL },
    { "sync", "Sync", "",
      "Lock the clock to the tempo: one value every 4 bars down to every "
      "sixteenth. Off uses the rate.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(NUM_SYNC - 1), 0.0f, NUM_SYNC,
      k_sync_choices },
    { "tempo", "Tempo", "BPM",
      "Tempo for the synced clock. Use bk_sample_hold_sync to follow a "
      "host transport's position as well.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
    { "clock", "Clock", "",
      "What takes a sample: the internal clock (rate or sync), rising "
      "edges on the trigger input, or notes only. Notes always sample.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_clock_choices },
    { "source", "Source", "",
      "What gets held: the signal input, or a fresh random value "
      "(-1 .. 1) each time.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_source_choices },
    { "glide", "Glide", "",
      "How each new value arrives: 0 jumps (crisp steps), higher values "
      "ease in over a growing fraction of the clock period.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static const bk_port_info k_inputs[2] = {
    { "in", "In", "", "Signal to sample (source = input). Nominally -1 .. 1; any range passes.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "trig", "Trigger", "",
      "Clock = trigger input: a sample is taken each time this rises "
      "through 0.5 (re-armed below 0.25). Gates, LFOs and pulses all work.",
      BK_PORT_CONTROL, 0.0f, 1.0f },
};
static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "Held value, gliding if glide is up.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static double sync_beats(int index) {
    if (index == BK_SAMPLE_HOLD_SYNC_4_BARS) return 16.0;
    if (index == BK_SAMPLE_HOLD_SYNC_2_BARS) return 8.0;
    return dsp_division_beats(index - BK_SAMPLE_HOLD_SYNC_1_1);
}

static void update_derived(bk_sample_hold *s) {
    const float *p = s->params;
    int sync = (int)p[BK_SAMPLE_HOLD_SYNC];
    double tempo = p[BK_SAMPLE_HOLD_TEMPO];
    double period;
    s->phase_inc = (double)p[BK_SAMPLE_HOLD_RATE] / s->sample_rate;
    s->beat_inc = tempo / 60.0 / s->sample_rate;
    if (sync == BK_SAMPLE_HOLD_SYNC_OFF) {
        s->cycle_beats = 0.0;
        period = 1.0 / (double)p[BK_SAMPLE_HOLD_RATE];
    } else {
        s->cycle_beats = sync_beats(sync);
        period = s->cycle_beats * 60.0 / tempo;
    }
    double glide = p[BK_SAMPLE_HOLD_GLIDE];
    s->glide_coef = glide > 0.0 ? bk_onepole_tau(0.4 * glide * period, s->sample_rate) : 1.0;
    s->clock = (int)p[BK_SAMPLE_HOLD_CLOCK];
    s->random = (int)p[BK_SAMPLE_HOLD_SOURCE] == BK_SAMPLE_HOLD_RANDOM;
}

bk_status bk_sample_hold_init(bk_sample_hold *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->seed = dsp_rng_seed(0);
    for (int i = 0; i < BK_SAMPLE_HOLD_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s);
    bk_sample_hold_reset(s);
    return BK_OK;
}

void bk_sample_hold_reset(bk_sample_hold *s) {
    s->phase = 0.0;
    s->beat = 0.0;
    s->last_cycle = 0.0;
    s->held = 0.0;
    s->out = 0.0;
    s->armed = 1;
    s->pending = 1;
    s->rng = s->seed;
}

void bk_sample_hold_set_param(bk_sample_hold *s, int param, float value) {
    if (param < 0 || param >= BK_SAMPLE_HOLD_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s);
    if (param == BK_SAMPLE_HOLD_SYNC && s->cycle_beats > 0.0)
        s->last_cycle = floor(s->beat / s->cycle_beats);   /* no spurious tick */
}

float bk_sample_hold_get_param(const bk_sample_hold *s, int param) {
    if (param < 0 || param >= BK_SAMPLE_HOLD_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_sample_hold_seed(bk_sample_hold *s, uint32_t seed) {
    s->seed = dsp_rng_seed(seed);
    s->rng = s->seed;
}

void bk_sample_hold_sync(bk_sample_hold *s, double beat) {
    if (beat == beat) s->beat = beat;   /* ignore NaN */
}

void bk_sample_hold_trigger(bk_sample_hold *s) {
    s->pending = 1;
    if (s->cycle_beats <= 0.0) s->phase = 0.0;
}

float bk_sample_hold_tick(bk_sample_hold *s, float in, float trig) {
    int fire = s->pending;
    s->pending = 0;

    if (s->clock == BK_SAMPLE_HOLD_CLOCK_INTERNAL) {
        if (s->cycle_beats > 0.0) {
            double cyc = floor(s->beat / s->cycle_beats);
            if (cyc != s->last_cycle) fire = 1;
            s->last_cycle = cyc;
        } else {
            if (s->phase >= 1.0) {
                s->phase -= floor(s->phase);
                fire = 1;
            }
            s->phase += s->phase_inc;
        }
    } else if (s->clock == BK_SAMPLE_HOLD_CLOCK_TRIGGER) {
        if (s->armed && trig >= 0.5f) {
            fire = 1;
            s->armed = 0;
        } else if (trig < 0.25f) {
            s->armed = 1;
        }
    }
    s->beat += s->beat_inc;

    if (fire) {
        if (s->random) s->held = dsp_rng_bipolar(&s->rng);
        else if (in == in) s->held = (double)in;
    }
    s->out += s->glide_coef * (s->held - s->out);
    return (float)s->out;
}

void bk_sample_hold_process(bk_sample_hold *s, const float *in, const float *trig,
                            float *out, int frames) {
    for (int i = 0; i < frames; i++)
        out[i] = bk_sample_hold_tick(s, in[i], trig ? trig[i] : 0.0f);
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_sample_hold_init((bk_sample_hold *)u, sr);
}
static void  g_reset(void *u) { bk_sample_hold_reset((bk_sample_hold *)u); }
static void  g_set(void *u, int p, float v) { bk_sample_hold_set_param((bk_sample_hold *)u, p, v); }
static float g_get(const void *u, int p) { return bk_sample_hold_get_param((const bk_sample_hold *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_sample_hold_process((bk_sample_hold *)u, in[0], in[1], out[0], n);
}
static void g_note_on(void *u, float hz, float vel) {
    (void)hz; (void)vel;
    bk_sample_hold_trigger((bk_sample_hold *)u);
}
static void g_seed(void *u, uint32_t seed) { bk_sample_hold_seed((bk_sample_hold *)u, seed); }

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_sample_hold *x = (bk_sample_hold *)u;
    if (t->tempo > 0.0) bk_sample_hold_set_param(x, BK_SAMPLE_HOLD_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_sample_hold_sync(x, t->beat);
}

const bk_unit_class bk_sample_hold_class = {
    .id = "sample_hold",
    .name = "Sample & Hold",
    .category = "control",
    .description = "Takes a value on each clock tick and holds it: stepped random modulation "
        "or a stepped copy of any control input. Free-running from hours per step to "
        "audio-ish rates, tempo-synced, or clocked by a trigger input or notes; glide "
        "eases the steps.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 1,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = BK_SAMPLE_HOLD_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_sample_hold),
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
