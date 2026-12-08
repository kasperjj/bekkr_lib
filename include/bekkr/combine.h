/*
 * bk_combine — modulation math: two control inputs, one result.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Combines two control signals (a, b) with a math operation, so one
 * modulation can shape another: average two LFOs into a compound
 * motion, multiply an LFO by an envelope so its depth swells with each
 * note, take the max of two envelopes, compare a slow LFO against a
 * threshold for a gate, or sample a on b's rising edges.
 *
 * Each input has an attenuverter (gain -1 .. 1) applied first, so b can
 * be inverted or scaled down before the op.
 *
 * Ops: average (a+b)/2; sum a+b; difference a-b; multiply a·b; min;
 * max; greater (1 while a > b, else 0: a comparator / gate); sample &
 * hold (a is sampled each time b rises through 0.5, re-armed below
 * 0.25). Sum and difference are clipped to -1 .. 1; the other ops
 * pass whatever range their inputs have.
 *
 * Inputs: 0 = a, 1 = b (control, nominally -1 .. 1). Output: control,
 * -1 .. 1.
 *
 * Example (LFO depth follows an envelope):
 *   bk_combine c;
 *   bk_combine_init(&c, sr);
 *   bk_combine_set_param(&c, BK_COMBINE_OP, BK_COMBINE_MULTIPLY);
 *   for each sample:
 *     float m = bk_combine_tick(&c, lfo_value, env_value);
 *     cutoff = bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                                base_cutoff, 0.3f * m);
 */
#ifndef BEKKR_COMBINE_H
#define BEKKR_COMBINE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_combine_param {
    BK_COMBINE_OP = 0,     /* enum bk_combine_op, default average */
    BK_COMBINE_GAIN_A,     /* -1 .. 1, default 1 */
    BK_COMBINE_GAIN_B,     /* -1 .. 1, default 1 */
    BK_COMBINE_NUM_PARAMS
} bk_combine_param;

typedef enum bk_combine_op {
    BK_COMBINE_AVERAGE = 0,
    BK_COMBINE_SUM,
    BK_COMBINE_DIFFERENCE,
    BK_COMBINE_MULTIPLY,
    BK_COMBINE_MIN,
    BK_COMBINE_MAX,
    BK_COMBINE_GREATER,
    BK_COMBINE_SAMPLE_HOLD
} bk_combine_op;

typedef struct bk_combine {
    float  params[BK_COMBINE_NUM_PARAMS];
    double sample_rate;
    int    op;
    /* sample & hold state */
    double held;
    int    armed;
} bk_combine;

bk_status bk_combine_init(bk_combine *c, float sample_rate);
/* Clears the sample & hold memory. */
void  bk_combine_reset(bk_combine *c);
void  bk_combine_set_param(bk_combine *c, int param, float value);
float bk_combine_get_param(const bk_combine *c, int param);
float bk_combine_tick(bk_combine *c, float a, float b);
void  bk_combine_process(bk_combine *c, const float *a, const float *b, float *out, int frames);

extern const bk_unit_class bk_combine_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_COMBINE_H */
