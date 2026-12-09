/*
 * bk_kick — classic analog drum machine kick.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A sine thump with a fast downward pitch sweep and an exponential
 * decay: from a tight, clicky punch (short decay, big sweep) to a long
 * booming sub tail (long decay, low tune). Shape drives the sine toward
 * a square for a harder, more distorted kick. Generator: no input, mono
 * output, peaks at ±velocity.
 *
 * Topology: one sine oscillator whose frequency is `tune` raised by a
 * pitch envelope (fixed 30 ms time constant, depth `pitch_sweep`), then
 * tanh waveshaping normalized to ±1, then an exponential amp envelope.
 * Each trigger restarts the phase at 0, so every hit has the same
 * attack. Once the amp envelope falls below -80 dB the voice idles.
 *
 * Triggering: bk_kick_trigger(). Through the generic class, note_on
 * fires the kick and ignores the note frequency; there is no note_off.
 *
 * Example:
 *   bk_kick k;
 *   bk_kick_init(&k, 48000.0f);
 *   bk_kick_set_param(&k, BK_KICK_DECAY, 0.8f);
 *   bk_kick_trigger(&k, 1.0f);
 *   bk_kick_process(&k, out, n);
 */
#ifndef BEKKR_KICK_H
#define BEKKR_KICK_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_kick_param {
    BK_KICK_TUNE = 0,     /* Hz, 30 .. 150, default 67.08 */
    BK_KICK_DECAY,        /* s, 0.008 .. 2, default 0.506 */
    BK_KICK_PITCH_SWEEP,  /* st, 0 .. 36, default 21.6 */
    BK_KICK_SHAPE,        /* 0 .. 1, default 0.3 */
    BK_KICK_NUM_PARAMS
} bk_kick_param;

typedef struct bk_kick {
    float  params[BK_KICK_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double amp_coef;     /* amp envelope one-pole coefficient */
    double pitch_coef;   /* pitch envelope one-pole coefficient */
    /* state */
    double phase;        /* 0 .. 1 */
    double amp;          /* amp envelope */
    double pitch_env;    /* 1 at trigger, decays to 0 */
} bk_kick;

bk_status bk_kick_init(bk_kick *k, float sample_rate);
/* Silence the voice. */
void  bk_kick_reset(bk_kick *k);
void  bk_kick_set_param(bk_kick *k, int param, float value);
float bk_kick_get_param(const bk_kick *k, int param);
/* Fire the kick. `velocity` 0 .. 1 sets the peak level. Retriggers
 * immediately (no crossfade), like the hardware it imitates. */
void  bk_kick_trigger(bk_kick *k, float velocity);
float bk_kick_tick(bk_kick *k);
void  bk_kick_process(bk_kick *k, float *out, int frames);
/* Nonzero while the hit is still sounding (amp envelope above -80 dB). */
int   bk_kick_active(const bk_kick *k);

extern const bk_unit_class bk_kick_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_KICK_H */
