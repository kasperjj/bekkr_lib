/*
 * bk_step_sequencer — 8-step modulation sequencer (0 .. 1 per step).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Eight step values play in turn and become the output: per-note accent
 * patterns into a VCA, a stepped filter melody, rhythmic changes to any
 * parameter. `length` uses the first 1 .. 8 steps; `direction` plays
 * them forward, backward, ping-pong (the end steps once each) or in
 * random order. `glide` slides from one step to the next over a time
 * in seconds with a linear, exponential (fast then settling) or S-curve
 * shape; 0 jumps.
 *
 * Advance: with `sync` = Notes (the default) every note_on (or
 * bk_step_sequencer_advance) moves to the next step, and the first note
 * after a reset plays step 1. With a division chosen, the sequencer
 * runs on its own clock at `tempo`, one step per division, positioned
 * on the beat grid: bk_step_sequencer_sync() follows a host transport.
 * With `retrigger`, note_on then restarts the pattern at step 1.
 *
 * Step values are params, so they can themselves be modulated; the
 * output follows the current step's value live.
 *
 * Output: out, unipolar 0 .. 1.
 *
 * Example — per-note accents on a VCA:
 *   bk_step_sequencer s;
 *   bk_step_sequencer_init(&s, 48000.0f);
 *   bk_step_sequencer_set_param(&s, BK_STEP_SEQUENCER_STEP_1 + 2, 0.3f);
 *   // on each note: bk_step_sequencer_advance(&s);
 *   const bk_param_info *g = &bk_vca_class.params[BK_VCA_GAIN];
 *   float m = bk_step_sequencer_tick(&s);
 *   bk_vca_set_param(&v, BK_VCA_GAIN, bk_param_modulate(g, 0.0f, m));
 */
#ifndef BEKKR_STEP_SEQUENCER_H
#define BEKKR_STEP_SEQUENCER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_STEP_SEQUENCER_MAX_STEPS 8

typedef enum bk_step_sequencer_param {
    BK_STEP_SEQUENCER_STEP_1 = 0,   /* 0 .. 1; defaults 1, .8, .6, .8, 1, .8, .6, .8 */
    BK_STEP_SEQUENCER_STEP_8 = 7,   /* steps 1 .. 8 are params 0 .. 7 */
    BK_STEP_SEQUENCER_LENGTH,       /* int, 1 .. 8, default 8 */
    BK_STEP_SEQUENCER_DIRECTION,    /* enum bk_step_sequencer_direction, default forward */
    BK_STEP_SEQUENCER_SYNC,         /* 0 = notes, 1.. = clock division as bk_lfo, default 0 */
    BK_STEP_SEQUENCER_TEMPO,        /* BPM, 20 .. 300, default 120 */
    BK_STEP_SEQUENCER_GLIDE,        /* s, 0 .. 2, default 0 */
    BK_STEP_SEQUENCER_GLIDE_SHAPE,  /* enum bk_step_sequencer_glide_shape, default linear */
    BK_STEP_SEQUENCER_RETRIGGER,    /* bool, default 0: clocked: note_on restarts */
    BK_STEP_SEQUENCER_NUM_PARAMS
} bk_step_sequencer_param;

typedef enum bk_step_sequencer_direction {
    BK_STEP_SEQUENCER_FORWARD = 0,
    BK_STEP_SEQUENCER_BACKWARD,
    BK_STEP_SEQUENCER_PING_PONG,
    BK_STEP_SEQUENCER_RANDOM
} bk_step_sequencer_direction;

typedef enum bk_step_sequencer_glide_shape {
    BK_STEP_SEQUENCER_GLIDE_LINEAR = 0,
    BK_STEP_SEQUENCER_GLIDE_EXP,
    BK_STEP_SEQUENCER_GLIDE_SCURVE
} bk_step_sequencer_glide_shape;

typedef struct bk_step_sequencer {
    float    params[BK_STEP_SEQUENCER_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   beat_inc, step_beats, glide_inc;
    /* state */
    double   beat;
    double   count;       /* steps advanced (notes) / grid slot (clocked) */
    int      step;        /* current step index, 0 .. 7 */
    int      fresh;       /* notes mode: first note plays step 1 */
    double   from, t;     /* glide start value, glide progress 0 .. 1 */
    double   out;
    uint32_t seed, rng;
} bk_step_sequencer;

bk_status bk_step_sequencer_init(bk_step_sequencer *s, float sample_rate);
void  bk_step_sequencer_reset(bk_step_sequencer *s);
void  bk_step_sequencer_set_param(bk_step_sequencer *s, int param, float value);
float bk_step_sequencer_get_param(const bk_step_sequencer *s, int param);
void  bk_step_sequencer_seed(bk_step_sequencer *s, uint32_t seed);
/* Notes mode: move to the next step (what note_on does). */
void  bk_step_sequencer_advance(bk_step_sequencer *s);
/* Go back to step 1 (gliding from the current value). */
void  bk_step_sequencer_restart(bk_step_sequencer *s);
/* Clocked mode: jump the beat clock to `beat` (quarter notes). */
void  bk_step_sequencer_sync(bk_step_sequencer *s, double beat);
/* Current step index, 0 .. 7 (for displays). */
int   bk_step_sequencer_current_step(const bk_step_sequencer *s);
float bk_step_sequencer_tick(bk_step_sequencer *s);
void  bk_step_sequencer_process(bk_step_sequencer *s, float *out, int frames);

extern const bk_unit_class bk_step_sequencer_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_STEP_SEQUENCER_H */
