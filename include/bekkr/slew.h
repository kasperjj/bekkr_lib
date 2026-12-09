/*
 * bk_slew — slew limiter / lag for control signals.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Follows its control input but can't change faster than the rise and
 * fall times allow. Soften a stepped sequence into glides, ease the
 * jumps of a random source into a slow drift, give an envelope a slower
 * release, or (rise short, fall long) build a peak-hold. Separate rise
 * and fall times make asymmetric shapes: a fast-up, slow-down lag turns
 * gates into swells with long tails.
 *
 * Modes: exponential (a one-pole lag: fast at first, easing into the
 * target; reaches ~95% of a step in the set time) or linear (a constant
 * rate: a step of 1.0 takes exactly the set time, bigger steps
 * proportionally longer, like an analog slew limiter). A time of 0
 * passes the input straight through.
 *
 * Control input in, control output out. Nominal range -1 .. 1, but any
 * range passes through unchanged.
 *
 * Example (glide a stepped sequence into a filter):
 *   bk_slew s;
 *   bk_slew_init(&s, sr);
 *   bk_slew_set_param(&s, BK_SLEW_RISE, 0.08f);
 *   bk_slew_set_param(&s, BK_SLEW_FALL, 0.08f);
 *   for each sample:
 *     float m = bk_slew_tick(&s, step_value);     // -1 .. 1
 *     cutoff = bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                                base_cutoff, 0.3f * m);
 */
#ifndef BEKKR_SLEW_H
#define BEKKR_SLEW_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_slew_param {
    BK_SLEW_RISE = 0,   /* s, 0 .. 10, default 0.5: time for upward moves */
    BK_SLEW_FALL,       /* s, 0 .. 10, default 0.5: time for downward moves */
    BK_SLEW_MODE,       /* enum bk_slew_mode, default exponential */
    BK_SLEW_NUM_PARAMS
} bk_slew_param;

typedef enum bk_slew_mode {
    BK_SLEW_EXPONENTIAL = 0,  /* one-pole lag, ~95% of a step in the time */
    BK_SLEW_LINEAR            /* constant rate: 1.0 of change per time */
} bk_slew_mode;

typedef struct bk_slew {
    float  params[BK_SLEW_NUM_PARAMS];
    double sample_rate;
    /* derived: one-pole coefficients (exponential) or max step per
     * sample (linear) for rising and falling */
    double up, down;
    int    linear;
    /* state */
    double value;
} bk_slew;

bk_status bk_slew_init(bk_slew *s, float sample_rate);
/* Output back to 0. */
void  bk_slew_reset(bk_slew *s);
void  bk_slew_set_param(bk_slew *s, int param, float value);
float bk_slew_get_param(const bk_slew *s, int param);
float bk_slew_tick(bk_slew *s, float in);
void  bk_slew_process(bk_slew *s, const float *in, float *out, int frames);

extern const bk_unit_class bk_slew_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SLEW_H */
