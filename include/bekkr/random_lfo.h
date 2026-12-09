/*
 * bk_random_lfo — random modulation: stepped (sample & hold) or smooth.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Picks a new random value once per cycle. Stepped mode holds it — the
 * classic sample-and-hold sound on a filter cutoff — optionally gliding
 * into each new value (`glide`). Smooth mode curves from one value to
 * the next over the cycle, for organic, never-repeating wobble.
 *
 * `change` sets how far each new value may move: 1 picks a fresh value
 * anywhere in -1 .. 1, lower values take a random step of at most
 * ±2·change from the last one (folded back at the edges) — a drunken
 * walk that wanders instead of jumping.
 *
 * Rate and sync work like bk_lfo: free-running in Hz (or cycles per
 * minute in `slow` mode), or tempo-synced from 16 bars to 1/32 with the
 * steps landing on the beat grid (bk_random_lfo_sync follows a host
 * transport). With `retrigger`, note_on draws a new value at once and
 * restarts the cycle.
 *
 * Randomness: bk_random_lfo_seed() makes the sequence repeatable; it
 * restarts from the seed on every reset.
 *
 * Output: out, bipolar -1 .. 1.
 *
 * Example — random filter steps, one per sixteenth at 128 BPM:
 *   bk_random_lfo r;
 *   bk_random_lfo_init(&r, 48000.0f);
 *   bk_random_lfo_set_param(&r, BK_RANDOM_LFO_SYNC, 15);   // 1/16
 *   bk_random_lfo_set_param(&r, BK_RANDOM_LFO_TEMPO, 128.0f);
 *   const bk_param_info *cut = &bk_svf_class.params[BK_SVF_CUTOFF];
 *   float m = bk_random_lfo_tick(&r);
 *   bk_svf_set_param(&f, BK_SVF_CUTOFF, bk_param_modulate(cut, 1200.0f, 0.25f * m));
 */
#ifndef BEKKR_RANDOM_LFO_H
#define BEKKR_RANDOM_LFO_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_random_lfo_param {
    BK_RANDOM_LFO_MODE = 0,   /* enum bk_random_lfo_mode, default stepped */
    BK_RANDOM_LFO_RATE,       /* Hz (per minute when slow), 0.01 .. 100, default 2 */
    BK_RANDOM_LFO_SLOW,       /* bool, default 0 */
    BK_RANDOM_LFO_SYNC,       /* 0 = off, 1.. = division as bk_lfo, default 0 */
    BK_RANDOM_LFO_TEMPO,      /* BPM, 20 .. 300, default 120 */
    BK_RANDOM_LFO_CHANGE,     /* 0 .. 1, default 1: step size of the walk */
    BK_RANDOM_LFO_GLIDE,      /* 0 .. 1, default 0: stepped-mode glide, share of a cycle */
    BK_RANDOM_LFO_RETRIGGER,  /* bool, default 0 */
    BK_RANDOM_LFO_NUM_PARAMS
} bk_random_lfo_param;

typedef enum bk_random_lfo_mode {
    BK_RANDOM_LFO_STEPPED = 0,
    BK_RANDOM_LFO_SMOOTH
} bk_random_lfo_mode;

typedef struct bk_random_lfo {
    float    params[BK_RANDOM_LFO_NUM_PARAMS];
    double   sample_rate;
    /* derived */
    double   inc, beat_inc, cycle_beats;
    double   glide_coef;
    /* state */
    double   beat, phase;
    double   prev, next;   /* value at the start / end of this cycle */
    double   held;         /* stepped output after glide */
    uint32_t seed, rng;
} bk_random_lfo;

bk_status bk_random_lfo_init(bk_random_lfo *r, float sample_rate);
void  bk_random_lfo_reset(bk_random_lfo *r);
void  bk_random_lfo_set_param(bk_random_lfo *r, int param, float value);
float bk_random_lfo_get_param(const bk_random_lfo *r, int param);
void  bk_random_lfo_seed(bk_random_lfo *r, uint32_t seed);
/* Jump the beat clock to `beat` (quarter notes). When synced, the cycle
 * phase snaps onto the grid. */
void  bk_random_lfo_sync(bk_random_lfo *r, double beat);
/* Draw a new value now and restart the cycle. */
void  bk_random_lfo_retrigger(bk_random_lfo *r);
float bk_random_lfo_tick(bk_random_lfo *r);
void  bk_random_lfo_process(bk_random_lfo *r, float *out, int frames);

extern const bk_unit_class bk_random_lfo_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_RANDOM_LFO_H */
