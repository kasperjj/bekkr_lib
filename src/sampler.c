/*
 * bk_sampler — see include/bekkr/sampler.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "bekkr/sampler.h"

#define TAIL_SECONDS 0.005

static const char *const k_directions[] = { "Forward", "Reverse" };
static const char *const k_loops[] = { "Off", "Forward", "Alternate" };
static const char *const k_modes[] = { "Gate", "One shot" };

static const bk_param_info k_params[BK_SAMPLER_NUM_PARAMS] = {
    { "tune", "Tune", "st",
      "Transpose in semitones.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "fine", "Fine", "cents",
      "Fine tuning in cents.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -100.0f, 100.0f, 0.0f, 0, NULL },
    { "key_track", "Key Track", "",
      "How far the pitch follows the note: 1 plays chromatically from the root "
      "key, 0.5 moves half as far, 0 plays every note at the recorded pitch (drum "
      "hits, attack noises).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "start", "Start", "",
      "Where playback begins, as a fraction of the sample (counted from the end "
      "when reversed): skip a slow attack, or start inside a texture.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "direction", "Direction", "",
      "Forward, or reverse from the end backwards.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_directions },
    { "loop", "Loop", "",
      "Off plays once; forward wraps from the loop end to its start (a sustain "
      "loop); alternate bounces back and forth between the loop points.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 2.0f, 0.0f, 3, k_loops },
    { "loop_start", "Loop Start", "",
      "Start of the loop region, as a fraction of the sample.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "loop_end", "Loop End", "",
      "End of the loop region, as a fraction of the sample.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "loop_fade", "Loop Fade", "",
      "Crossfade at a forward loop's seam, as a fraction of the loop: the end "
      "fades into the audio just before the loop start (so it needs that much "
      "audio there), smoothing loops not cut at a zero crossing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 0.5f, 0.0f, 0, NULL },
    { "mode", "Mode", "",
      "Gate releases on note off; one shot ignores note off and plays through "
      "to the end of the sample, without looping.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 2, k_modes },
    { "attack", "Attack", "s",
      "Linear fade-in time at each note. 0 starts at full level.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 10.0f, 0.0f, 0, NULL },
    { "release", "Release", "s",
      "Linear fade-out time from full level after note off (gate mode).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.001f, 30.0f, 0.05f, 0, NULL },
    { "velocity", "Velocity", "",
      "How much velocity sets the level: 0 ignores it, 1 makes level follow it "
      "fully.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "level", "Level", "",
      "Output level, a linear multiplier.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
};

static int valid_sample(const bk_sample *s) {
    return s && s->data && s->frames >= 1 && (s->channels == 1 || s->channels == 2) &&
           s->sample_rate > 0.0f && isfinite(s->sample_rate) &&
           s->root_key >= 0.0f && s->root_key <= 127.0f;
}

/* ── Reading ──────────────────────────────────────────────────────── */

static inline float at(const bk_sample *smp, long i, int ch) {
    if (i < 0) i = 0;
    else if (i >= smp->frames) i = smp->frames - 1;
    return smp->data[i * smp->channels + ch];
}

/* 4-point, 3rd-order Hermite interpolation at fractional frame x. */
static float read_ch(const bk_sample *smp, double x, int ch) {
    double fl = floor(x);
    long i = (long)fl;
    float f = (float)(x - fl);
    float y0 = at(smp, i - 1, ch), y1 = at(smp, i, ch);
    float y2 = at(smp, i + 1, ch), y3 = at(smp, i + 2, ch);
    float c1 = 0.5f * (y2 - y0);
    float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * f + c2) * f + c1) * f + y1;
}

/* Loop region in frames; returns 0 when looping does not apply. */
static int loop_region(const bk_sampler *s, double *ls, double *le) {
    if ((int)s->params[BK_SAMPLER_LOOP] == BK_SAMPLER_LOOP_OFF) return 0;
    if ((int)s->params[BK_SAMPLER_MODE] == BK_SAMPLER_ONE_SHOT) return 0;
    double last = (double)(s->sample.frames - 1);
    double a = s->params[BK_SAMPLER_LOOP_START] * last;
    double b = s->params[BK_SAMPLER_LOOP_END] * last;
    if (b < a) { double t = a; a = b; b = t; }
    if (b - a < 1.0) return 0;
    *ls = a;
    *le = b;
    return 1;
}

/* The head's current frame (both channels), loop crossfade included. */
static void read_head(const bk_sampler *s, const bk_sampler_head *h, float v[2]) {
    const bk_sample *smp = &s->sample;
    int nc = smp->channels;
    for (int c = 0; c < nc; c++) v[c] = read_ch(smp, h->pos, c);
    double ls, le;
    if ((int)s->params[BK_SAMPLER_LOOP] != BK_SAMPLER_LOOP_FORWARD || !loop_region(s, &ls, &le))
        return;
    double len = le - ls;
    double fade = s->params[BK_SAMPLER_LOOP_FADE] * len;
    double d, partner;
    if (h->dir > 0) {
        if (fade > ls) fade = ls;
        d = le - h->pos;
        partner = h->pos - len;
    } else {
        double room = (double)(smp->frames - 1) - le;
        if (fade > room) fade = room;
        d = h->pos - ls;
        partner = h->pos + len;
    }
    if (!(fade > 0.0) || d >= fade || d < 0.0) return;
    float g = (float)(1.0 - d / fade);
    for (int c = 0; c < nc; c++) v[c] += g * (read_ch(smp, partner, c) - v[c]);
}

/* Moves a head on by one output sample; returns 0 once it has run off
 * the sample. */
static int advance(const bk_sampler *s, bk_sampler_head *h) {
    h->pos += h->dir * h->inc;
    double ls, le;
    if (loop_region(s, &ls, &le)) {
        double len = le - ls;
        if ((int)s->params[BK_SAMPLER_LOOP] == BK_SAMPLER_LOOP_FORWARD) {
            if (h->dir > 0 && h->pos >= le) h->pos = ls + fmod(h->pos - ls, len);
            else if (h->dir < 0 && h->pos < ls) h->pos = le - fmod(le - h->pos, len);
        } else {
            if (h->dir > 0 && h->pos >= le) {
                h->pos = le - (h->pos - le);
                h->dir = -1;
                if (h->pos < ls) h->pos = ls;
            } else if (h->dir < 0 && h->pos <= ls) {
                h->pos = ls + (ls - h->pos);
                h->dir = 1;
                if (h->pos > le) h->pos = le;
            }
        }
    }
    return h->pos >= 0.0 && h->pos <= (double)(s->sample.frames - 1);
}

/* ── Typed API ────────────────────────────────────────────────────── */

static void update_inc(bk_sampler *s) {
    if (!s->has_sample) return;
    double semis = s->params[BK_SAMPLER_KEY_TRACK] * (s->key - s->sample.root_key) +
                   s->params[BK_SAMPLER_TUNE] + s->params[BK_SAMPLER_FINE] / 100.0;
    s->head.inc = pow(2.0, semis / 12.0) * s->sample.sample_rate / s->sample_rate;
}

static void update_env(bk_sampler *s) {
    float a = s->params[BK_SAMPLER_ATTACK];
    s->attack_step = a > 0.0f ? (float)(1.0 / (a * s->sample_rate)) : 1.0f;
    s->release_step = (float)(1.0 / (s->params[BK_SAMPLER_RELEASE] * s->sample_rate));
}

bk_status bk_sampler_init(bk_sampler *s, float sample_rate) {
    if (!s || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    for (int i = 0; i < BK_SAMPLER_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    s->key = 60.0f;
    s->tail_step = (float)(1.0 / (TAIL_SECONDS * sample_rate));
    update_env(s);
    bk_sampler_reset(s);
    return BK_OK;
}

bk_status bk_sampler_set_sample(bk_sampler *s, const bk_sample *sample) {
    if (!s) return BK_ERR_ARGUMENT;
    if (sample && !valid_sample(sample)) return BK_ERR_ARGUMENT;
    s->has_sample = sample != NULL;
    if (sample) s->sample = *sample;
    else memset(&s->sample, 0, sizeof(s->sample));
    bk_sampler_reset(s);
    return BK_OK;
}

void bk_sampler_reset(bk_sampler *s) {
    s->stage = 0;
    s->env = 0.0f;
    s->note = 0.0f;
    s->tail_gain = 0.0f;
    memset(&s->head, 0, sizeof(s->head));
    s->head.dir = 1;
    update_inc(s);
}

void bk_sampler_set_param(bk_sampler *s, int param, float value) {
    if (param < 0 || param >= BK_SAMPLER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    switch (param) {
    case BK_SAMPLER_TUNE: case BK_SAMPLER_FINE: case BK_SAMPLER_KEY_TRACK:
        update_inc(s);
        break;
    case BK_SAMPLER_ATTACK: case BK_SAMPLER_RELEASE:
        update_env(s);
        break;
    default:
        break;
    }
}

float bk_sampler_get_param(const bk_sampler *s, int param) {
    if (param < 0 || param >= BK_SAMPLER_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_sampler_note_on(bk_sampler *s, float frequency, float velocity) {
    if (!(frequency > 0.0f) || !s->has_sample) return;
    if (velocity < 0.0f) velocity = 0.0f;
    if (velocity > 1.0f) velocity = 1.0f;
    /* hand the sounding playback over to the tail, which fades out */
    if (s->stage != 0) {
        s->tail = s->head;
        s->tail.level = s->env * s->velocity_gain;
        s->tail_gain = 1.0f;
    }
    float va = s->params[BK_SAMPLER_VELOCITY];
    s->velocity_gain = 1.0f - va + va * velocity;
    s->note = frequency;
    s->key = 69.0f + 12.0f * log2f(frequency / 440.0f);
    double last = (double)(s->sample.frames - 1);
    double start = s->params[BK_SAMPLER_START] * last;
    if ((int)s->params[BK_SAMPLER_DIRECTION] == BK_SAMPLER_REVERSE) {
        s->head.pos = last - start;
        s->head.dir = -1;
    } else {
        s->head.pos = start;
        s->head.dir = 1;
    }
    update_inc(s);
    if (s->attack_step >= 1.0f) { s->env = 1.0f; s->stage = 2; }
    else { s->env = 0.0f; s->stage = 1; }
}

void bk_sampler_note_off(bk_sampler *s, float frequency) {
    if (!(s->note > 0.0f) || !bk_same_note(frequency, s->note)) return;
    s->note = 0.0f;
    if ((int)s->params[BK_SAMPLER_MODE] == BK_SAMPLER_GATE && (s->stage == 1 || s->stage == 2))
        s->stage = 3;
}

int bk_sampler_active(const bk_sampler *s) {
    return s->stage != 0 || s->tail_gain > 0.0f;
}

void bk_sampler_process(bk_sampler *s, float *out_l, float *out_r, int frames) {
    const int stereo = s->has_sample && s->sample.channels == 2;
    const float level = s->params[BK_SAMPLER_LEVEL];
    for (int i = 0; i < frames; i++) {
        if (s->stage == 0 && !(s->tail_gain > 0.0f)) {
            for (int k = i; k < frames; k++) {
                out_l[k] = 0.0f;
                if (out_r) out_r[k] = 0.0f;
            }
            return;
        }
        float l = 0.0f, r = 0.0f, v[2];
        if (s->stage != 0) {
            if (s->stage == 1) {
                s->env += s->attack_step;
                if (s->env >= 1.0f) { s->env = 1.0f; s->stage = 2; }
            } else if (s->stage == 3) {
                s->env -= s->release_step;
                if (s->env <= 0.0f) { s->env = 0.0f; s->stage = 0; }
            }
            float g = s->env * s->velocity_gain * level;
            read_head(s, &s->head, v);
            l = v[0] * g;
            r = stereo ? v[1] * g : l;
            if (!advance(s, &s->head)) s->stage = 0;
        }
        if (s->tail_gain > 0.0f) {
            float g = s->tail.level * s->tail_gain * level;
            read_head(s, &s->tail, v);
            l += v[0] * g;
            r += (stereo ? v[1] : v[0]) * g;
            s->tail_gain -= s->tail_step;
            if (!advance(s, &s->tail)) s->tail_gain = 0.0f;
        }
        if (out_r) { out_l[i] = l; out_r[i] = r; }
        else out_l[i] = stereo ? 0.5f * (l + r) : l;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

typedef struct sampler_def {
    bk_unit_class cls;   /* must be first */
    bk_sample sample;
    char *id, *name;
} sampler_def;

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)mem; (void)size;
    bk_status st = bk_sampler_init((bk_sampler *)u, sr);
    if (st != BK_OK || cls == &bk_sampler_class || !cls) return st;
    return bk_sampler_set_sample((bk_sampler *)u, &((const sampler_def *)cls)->sample);
}
static void  g_reset(void *u) { bk_sampler_reset((bk_sampler *)u); }
static void  g_set(void *u, int p, float v) { bk_sampler_set_param((bk_sampler *)u, p, v); }
static float g_get(const void *u, int p) { return bk_sampler_get_param((const bk_sampler *)u, p); }
static void  g_process_mono(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_sampler_process((bk_sampler *)u, out[0], NULL, n);
}
static void  g_process_stereo(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_sampler_process((bk_sampler *)u, out[0], out[1], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_sampler_note_on((bk_sampler *)u, hz, vel); }
static void  g_note_off(void *u, float hz) { bk_sampler_note_off((bk_sampler *)u, hz); }
static int   g_active(const void *u) { return bk_sampler_active((const bk_sampler *)u); }

#define SAMPLER_REFERENCES \
    "O. Niemitalo, \"Polynomial interpolators for high-quality resampling of " \
    "oversampled audio\", 2001."

const bk_unit_class bk_sampler_class = {
    .id = "sampler",
    .name = "Sampler",
    .category = "oscillator",
    .description = "Plays a recorded sample the host provides, pitched by the note, "
        "with start offset, reverse, forward or back-and-forth loops with a "
        "crossfaded seam, gate or one-shot playback and click-free retriggers. "
        "Silent until a sample is set; bk_sampler_build makes a class bound to one.",
    .references = SAMPLER_REFERENCES,
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_SAMPLER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_sampler),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process_mono,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .active = g_active,
};

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

const bk_unit_class *bk_sampler_build(const bk_sample *sample, const char *id, const char *name) {
    if (!valid_sample(sample) || !id || !name) return NULL;
    sampler_def *d = (sampler_def *)calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->id = dup_str(id);
    d->name = dup_str(name);
    if (!d->id || !d->name) {
        free(d->id); free(d->name); free(d);
        return NULL;
    }
    d->cls = bk_sampler_class;
    d->cls.id = d->id;
    d->cls.name = d->name;
    d->cls.description = "Plays one recorded sample, pitched by the note (see bk_sampler).";
    d->cls.num_outputs = sample->channels;
    d->cls.process = sample->channels == 2 ? g_process_stereo : g_process_mono;
    d->sample = *sample;
    return &d->cls;
}

const bk_sample *bk_sampler_class_sample(const bk_unit_class *cls) {
    if (!cls || cls == &bk_sampler_class || cls->init != g_init) return NULL;
    return &((const sampler_def *)cls)->sample;
}

void bk_sampler_class_free(const bk_unit_class *cls) {
    if (!bk_sampler_class_sample(cls)) return;
    sampler_def *d = (sampler_def *)(void *)(uintptr_t)cls;
    free(d->id);
    free(d->name);
    free(d);
}
