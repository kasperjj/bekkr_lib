/*
 * bk_step_sequencer — see include/bekkr/step_sequencer.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * From the original mseq: eight 0 .. 100 steps (now 0 .. 1) and an
 * active step count, advanced by each incoming note. Added: an internal
 * tempo clock as an alternative to note advance, directions, glide
 * with the curve set of the original bend sequencer, retrigger and a
 * current-step query. Steps are read live, so modulating the current
 * step's value moves the output at once.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "modsource_common.h"
#include "bekkr/step_sequencer.h"

#define NSTEPS BK_STEP_SEQUENCER_MAX_STEPS

static const char *const k_dirs[] = { "Forward", "Backward", "Ping-pong", "Random" };
static const char *const k_sync[] = BK_MOD_SYNC_LABELS("Notes");
static const char *const k_glide_shapes[] = BK_MOD_GLIDE_SHAPE_LABELS;

#define STEP_PARAM(id, name, def)                                            \
    { id, name, "", "Value of this step, 0 .. 1.",                           \
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, def, 0, NULL }

static const bk_param_info k_params[BK_STEP_SEQUENCER_NUM_PARAMS] = {
    STEP_PARAM("step_1", "Step 1", 1.0f),
    STEP_PARAM("step_2", "Step 2", 0.8f),
    STEP_PARAM("step_3", "Step 3", 0.6f),
    STEP_PARAM("step_4", "Step 4", 0.8f),
    STEP_PARAM("step_5", "Step 5", 1.0f),
    STEP_PARAM("step_6", "Step 6", 0.8f),
    STEP_PARAM("step_7", "Step 7", 0.6f),
    STEP_PARAM("step_8", "Step 8", 0.8f),
    { "length", "Length", "",
      "How many steps the pattern uses, from the first. 3 against a 4/4 "
      "beat makes a shifting polyrhythm.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 8.0f, 8.0f, 0, NULL },
    { "direction", "Direction", "",
      "Play order: forward, backward, ping-pong (back and forth, end steps "
      "once) or random.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 3.0f, 0.0f, 4, k_dirs },
    { "sync", "Advance", "",
      "Notes: every note moves to the next step. A division: steps advance "
      "on their own at tempo, locked to the beat grid.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, (float)(BK_MOD_NUM_SYNC - 1), 0.0f,
      BK_MOD_NUM_SYNC, k_sync },
    { "tempo", "Tempo", "BPM",
      "Tempo of the internal clock when advancing by division. Use "
      "bk_step_sequencer_sync to follow a host transport.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 20.0f, 300.0f, 120.0f, 0, NULL },
    { "glide", "Glide", "s",
      "Time to slide from one step's value to the next. 0 jumps; 0.05 "
      "softens the steps; longer times turn the pattern into curves.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 2.0f, 0.0f, 0, NULL },
    { "glide_shape", "Glide Shape", "",
      "Curve of the slide: linear, exponential (fast start that settles "
      "into the value) or S-curve (eases out and in).",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_glide_shapes },
    { "retrigger", "Retrigger", "",
      "When advancing by division: every note restarts the pattern at "
      "step 1.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

static void update_derived(bk_step_sequencer *s) {
    double sr = s->sample_rate;
    s->beat_inc = (double)s->params[BK_STEP_SEQUENCER_TEMPO] / 60.0 / sr;
    s->step_beats = bk_mod_sync_beats((int)s->params[BK_STEP_SEQUENCER_SYNC]);
    double glide_samples = (double)s->params[BK_STEP_SEQUENCER_GLIDE] * sr;
    s->glide_inc = glide_samples > 1.0 ? 1.0 / glide_samples : 1.0;
}

/* Step index for position `count` in the play order (not random). */
static int map_step(const bk_step_sequencer *s, double count) {
    int len = (int)s->params[BK_STEP_SEQUENCER_LENGTH];
    if (len < 1) len = 1;
    switch ((int)s->params[BK_STEP_SEQUENCER_DIRECTION]) {
    case BK_STEP_SEQUENCER_BACKWARD:
        return len - 1 - (int)fmod(count, (double)len);
    case BK_STEP_SEQUENCER_PING_PONG: {
        if (len == 1) return 0;
        int m = (int)fmod(count, (double)(2 * len - 2));
        return m < len ? m : 2 * len - 2 - m;
    }
    default:
        return (int)fmod(count, (double)len);
    }
}

static int is_random(const bk_step_sequencer *s) {
    return (int)s->params[BK_STEP_SEQUENCER_DIRECTION] == BK_STEP_SEQUENCER_RANDOM;
}

static int next_step(bk_step_sequencer *s, double count) {
    if (!is_random(s)) return map_step(s, count);
    int len = (int)s->params[BK_STEP_SEQUENCER_LENGTH];
    return (int)(dsp_rng_u32(&s->rng) % (uint32_t)len);
}

static void go_to(bk_step_sequencer *s, int step) {
    if (step < 0) step = 0;
    if (step >= NSTEPS) step = NSTEPS - 1;
    s->step = step;
    s->from = s->out;
    s->t = (s->glide_inc >= 1.0) ? 1.0 : 0.0;
}

bk_status bk_step_sequencer_init(bk_step_sequencer *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_STEP_SEQUENCER_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    s->seed = dsp_rng_seed(0);
    update_derived(s);
    bk_step_sequencer_reset(s);
    return BK_OK;
}

void bk_step_sequencer_reset(bk_step_sequencer *s) {
    s->rng = s->seed;
    s->beat = 0.0;
    s->count = 0.0;
    s->fresh = 1;
    s->step = is_random(s) ? 0 : map_step(s, 0.0);
    s->out = s->params[s->step];
    s->from = s->out;
    s->t = 1.0;
}

void bk_step_sequencer_seed(bk_step_sequencer *s, uint32_t seed) {
    s->seed = dsp_rng_seed(seed);
    s->rng = s->seed;
}

void bk_step_sequencer_set_param(bk_step_sequencer *s, int param, float value) {
    if (param < 0 || param >= BK_STEP_SEQUENCER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s);
}

float bk_step_sequencer_get_param(const bk_step_sequencer *s, int param) {
    if (param < 0 || param >= BK_STEP_SEQUENCER_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_step_sequencer_advance(bk_step_sequencer *s) {
    if (s->fresh) {
        s->fresh = 0;
        s->count = 0.0;
    } else {
        s->count += 1.0;
        if (s->count >= 1e9) s->count = 0.0;
    }
    go_to(s, (s->count == 0.0 && is_random(s)) ? 0 : next_step(s, s->count));
}

void bk_step_sequencer_restart(bk_step_sequencer *s) {
    s->beat = 0.0;
    s->count = 0.0;
    s->fresh = (s->step_beats <= 0.0);   /* notes: the next note plays step 1 */
    go_to(s, is_random(s) ? 0 : map_step(s, 0.0));
}

void bk_step_sequencer_sync(bk_step_sequencer *s, double beat) {
    if (beat == beat && fabs(beat) < 1e12) s->beat = beat;
}

int bk_step_sequencer_current_step(const bk_step_sequencer *s) { return s->step; }

float bk_step_sequencer_tick(bk_step_sequencer *s) {
    if (s->step_beats > 0.0) {
        double slot = floor(s->beat / s->step_beats);
        if (slot != s->count) {
            s->count = slot;
            go_to(s, next_step(s, slot < 0.0 ? 0.0 : slot));
        } else if (!is_random(s)) {
            int want = map_step(s, slot < 0.0 ? 0.0 : slot);
            if (want != s->step) go_to(s, want);   /* length / direction changed */
        }
        s->beat += s->beat_inc;
        if (s->beat > 1e9) s->beat = bk_mod_frac(s->beat / 768.0) * 768.0;
    }
    double target = s->params[s->step];
    double k = bk_mod_glide_shape((int)s->params[BK_STEP_SEQUENCER_GLIDE_SHAPE], s->t);
    s->out = s->from + (target - s->from) * k;
    if (s->t < 1.0) {
        s->t += s->glide_inc;
        if (s->t > 1.0) s->t = 1.0;
    }
    return (float)s->out;
}

void bk_step_sequencer_process(bk_step_sequencer *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_step_sequencer_tick(s);
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[1] = {
    { "out", "Out", "", "Current step value (gliding), 0 .. 1.", BK_PORT_CONTROL, 0.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_step_sequencer_init((bk_step_sequencer *)u, sr);
}
static void  g_reset(void *u) { bk_step_sequencer_reset((bk_step_sequencer *)u); }
static void  g_set(void *u, int p, float v) { bk_step_sequencer_set_param((bk_step_sequencer *)u, p, v); }
static float g_get(const void *u, int p) { return bk_step_sequencer_get_param((const bk_step_sequencer *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_step_sequencer_process((bk_step_sequencer *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)hz; (void)vel;
    bk_step_sequencer *s = (bk_step_sequencer *)u;
    if (s->step_beats <= 0.0) bk_step_sequencer_advance(s);
    else if (s->params[BK_STEP_SEQUENCER_RETRIGGER] != 0.0f) bk_step_sequencer_restart(s);
}
static void  g_seed(void *u, uint32_t sd) { bk_step_sequencer_seed((bk_step_sequencer *)u, sd); }

/* Follow the host: its tempo always, its beat while it plays. */
static void g_transport(void *u, const bk_transport *t) {
    bk_step_sequencer *x = (bk_step_sequencer *)u;
    if (t->tempo > 0.0) bk_step_sequencer_set_param(x, BK_STEP_SEQUENCER_TEMPO, (float)t->tempo);
    if (t->playing && bk_transport_off_grid(x->beat, t->beat, x->beat_inc)) bk_step_sequencer_sync(x, t->beat);
}

const bk_unit_class bk_step_sequencer_class = {
    .id = "step_sequencer",
    .name = "Step Sequencer",
    .category = "control",
    .description = "Eight 0 .. 1 steps played in turn as a modulation signal: per-note "
        "accents, stepped filter patterns, rhythmic parameter changes. Advances on "
        "each note or on its own tempo clock; 1 .. 8 steps, forward, backward, "
        "ping-pong or random, with shaped glide between steps.",
    .references = NULL,
    .num_inputs = 0,
    .num_outputs = 1,
    .outputs = k_outputs,
    .num_params = BK_STEP_SEQUENCER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_step_sequencer),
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
