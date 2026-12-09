/*
 * bk_sampler — plays a recorded sample, pitched by the note.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The audio stays with the host: describe it with a bk_sample (32-bit
 * float frames, mono or interleaved stereo, its own sample rate and the
 * key it was recorded at) and keep it valid, unchanged, for as long as
 * any sampler plays it. Nothing is copied and nothing is allocated while
 * playing, so one sample can feed every voice of a poly.
 *
 * Each note reads the sample at a rate set by the note's distance from
 * the root key (scaled by key tracking, so 0 plays every note at the
 * recorded pitch: drum hits, attack noises), plus tune and fine, and
 * converts between the sample's rate and the host's. Reading is 4-point
 * cubic (Hermite) interpolation. Pitching far up aliases, as in any
 * plain resampler; keep samples within an octave or so of where they
 * play, or split them across keys with note zones.
 *
 * Playback can start part way in, run backwards, and loop a region
 * forwards or back and forth. A forward loop can crossfade its end into
 * the audio just before the loop start so loops that were not cut at a
 * zero crossing still run smoothly. Gate mode releases on note_off (the
 * loop keeps running through the release); one-shot mode ignores
 * note_off and plays through to the end, never looping. A new note
 * while one sounds restarts the sample, crossfading the old playback out
 * over 5 ms so retriggers do not click.
 *
 * Two ways to use it:
 *  - As a unit class bound to a sample: bk_sampler_build() returns a
 *    class whose instances all play that sample, with one output per
 *    sample channel. Use it like any unit: in a patch, as a bk_poly
 *    voice, as a layer under a synthesized body with note zones (several
 *    sampler classes with key zones make a multi-sample instrument).
 *  - Directly: bk_sampler_init(), bk_sampler_set_sample(), then the
 *    typed calls below. The registered "sampler" class (bk_sampler_class)
 *    is this form: it has no sample and stays silent until the host
 *    sets one on the instance; its single output mixes stereo to mono.
 *
 * Loop points and the start are fractions of the sample's length, so a
 * patch can modulate them; for loop points given in frames, divide by
 * the frame count.
 *
 * Example:
 *   bk_sample smp = { data, frames, 1, 44100.0f, 60.0f };
 *   const bk_unit_class *cls = bk_sampler_build(&smp, "piano_c4", "Piano C4");
 *   const bk_unit_class *poly = bk_poly_build(cls, 16, "piano", "Piano");
 *   ...
 *   bk_poly_class_free(poly);
 *   bk_sampler_class_free(cls);
 */
#ifndef BEKKR_SAMPLER_H
#define BEKKR_SAMPLER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A recorded sample, owned by the host. */
typedef struct bk_sample {
    const float *data;   /* frames × channels floats, interleaved */
    int   frames;        /* >= 1 */
    int   channels;      /* 1 or 2 */
    float sample_rate;   /* Hz the sample was recorded at */
    float root_key;      /* MIDI key at which it plays back unchanged, 0 .. 127 */
} bk_sample;

typedef enum bk_sampler_param {
    BK_SAMPLER_TUNE = 0,      /* semitones, -24 .. 24, default 0 */
    BK_SAMPLER_FINE,          /* cents, -100 .. 100, default 0 */
    BK_SAMPLER_KEY_TRACK,     /* 0 .. 1, default 1: 1 chromatic, 0 always the root pitch */
    BK_SAMPLER_START,         /* 0 .. 1, default 0: fraction into the sample */
    BK_SAMPLER_DIRECTION,     /* enum bk_sampler_direction, default forward */
    BK_SAMPLER_LOOP,          /* enum bk_sampler_loop, default off */
    BK_SAMPLER_LOOP_START,    /* 0 .. 1, default 0: fraction of the sample */
    BK_SAMPLER_LOOP_END,      /* 0 .. 1, default 1: fraction of the sample */
    BK_SAMPLER_LOOP_FADE,     /* 0 .. 0.5, default 0: crossfade, fraction of the loop */
    BK_SAMPLER_MODE,          /* enum bk_sampler_mode, default gate */
    BK_SAMPLER_ATTACK,        /* s, 0 .. 10, default 0 */
    BK_SAMPLER_RELEASE,       /* s, 0.001 .. 30, default 0.05 */
    BK_SAMPLER_VELOCITY,      /* 0 .. 1, default 1: how much velocity sets the level */
    BK_SAMPLER_LEVEL,         /* linear, 0 .. 2, default 1 */
    BK_SAMPLER_NUM_PARAMS
} bk_sampler_param;

typedef enum bk_sampler_direction {
    BK_SAMPLER_FORWARD = 0,
    BK_SAMPLER_REVERSE        /* from the end backwards; start counts from the end */
} bk_sampler_direction;

typedef enum bk_sampler_loop {
    BK_SAMPLER_LOOP_OFF = 0,
    BK_SAMPLER_LOOP_FORWARD,  /* wrap from the loop end back to its start */
    BK_SAMPLER_LOOP_ALTERNATE /* bounce back and forth between the loop points */
} bk_sampler_loop;

typedef enum bk_sampler_mode {
    BK_SAMPLER_GATE = 0,      /* note_off releases */
    BK_SAMPLER_ONE_SHOT       /* note_off ignored; plays to the end, no loop */
} bk_sampler_mode;

/* One playback position. Internal. */
typedef struct bk_sampler_head {
    double pos;          /* in sample frames */
    double inc;          /* frames per output sample, >= 0 */
    int    dir;          /* +1 or -1 */
    float  level;        /* envelope × velocity × level at handover */
} bk_sampler_head;

typedef struct bk_sampler {
    float  params[BK_SAMPLER_NUM_PARAMS];
    double sample_rate;
    bk_sample sample;
    int    has_sample;
    bk_sampler_head head, tail;
    float  note;         /* current note in Hz, 0 when none is held */
    float  key;          /* MIDI key of the latest note */
    float  velocity_gain;
    int    stage;        /* 0 idle, 1 attack, 2 sustain, 3 release */
    float  env, attack_step, release_step;
    float  tail_gain, tail_step;
} bk_sampler;

/* A unit class whose instances play `sample`, with one output per sample
 * channel. The bk_sample is copied; its data is not, and must outlive
 * the class. NULL if the sample is invalid or memory runs out. */
const bk_unit_class *bk_sampler_build(const bk_sample *sample, const char *id, const char *name);

/* Frees a class from bk_sampler_build (after every instance is gone).
 * NULL and bk_sampler_class are ignored. */
void bk_sampler_class_free(const bk_unit_class *cls);

/* The sample a class from bk_sampler_build plays, or NULL. */
const bk_sample *bk_sampler_class_sample(const bk_unit_class *cls);

bk_status bk_sampler_init(bk_sampler *s, float sample_rate);
/* Sets (or with NULL clears) the sample and silences playback. */
bk_status bk_sampler_set_sample(bk_sampler *s, const bk_sample *sample);
void  bk_sampler_reset(bk_sampler *s);
void  bk_sampler_set_param(bk_sampler *s, int param, float value);
float bk_sampler_get_param(const bk_sampler *s, int param);
void  bk_sampler_note_on(bk_sampler *s, float frequency, float velocity);
/* Releases `frequency` if it is the current note (gate mode). */
void  bk_sampler_note_off(bk_sampler *s, float frequency);
int   bk_sampler_active(const bk_sampler *s);
/* out_r may be NULL: a stereo sample is then mixed to mono in out_l.
 * A mono sample is copied to both when out_r is given. */
void  bk_sampler_process(bk_sampler *s, float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_sampler_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SAMPLER_H */
