/*
 * bk_ladder — nonlinear transistor-ladder style lowpass filter.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Warm and slightly dirty: every stage saturates, resonance steals bass
 * on its way to self-oscillation, and drive pushes the whole filter
 * harder into the grit. Less surgical than a state-variable filter, more
 * personality. Mono in, mono out.
 *
 * Topology: 2 or 4 cascaded one-pole stages, each with tanh saturation
 * on input and state, a one-sample-delayed global feedback path, and a
 * tiny fixed per-stage cutoff offset that mimics component mismatch.
 *
 * References:
 *   A. Huovilainen, "Non-linear digital implementation of the Moog
 *   ladder filter", Proc. DAFx-04, Naples, 2004.
 *
 * Example:
 *   bk_ladder f;
 *   bk_ladder_init(&f, 48000.0f);
 *   bk_ladder_set_param(&f, BK_LADDER_CUTOFF, 800.0f);
 *   bk_ladder_set_param(&f, BK_LADDER_RESONANCE, 0.7f);
 *   bk_ladder_process(&f, buf, buf, n);    // in place
 */
#ifndef BEKKR_LADDER_H
#define BEKKR_LADDER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_ladder_param {
    BK_LADDER_CUTOFF = 0,  /* Hz, 20 .. 20000, default 1550 */
    BK_LADDER_RESONANCE,   /* 0 .. 1, default 0; self-oscillates near 1 */
    BK_LADDER_DRIVE,       /* dB, 0 .. 20, default 0 */
    BK_LADDER_SLOPE,       /* enum bk_ladder_slope, default 24 dB */
    BK_LADDER_NUM_PARAMS
} bk_ladder_param;

typedef enum bk_ladder_slope {
    BK_LADDER_SLOPE_12DB = 0,  /* 2 stages: brighter, gentler */
    BK_LADDER_SLOPE_24DB = 1   /* 4 stages: the classic dark squelch */
} bk_ladder_slope;

typedef struct bk_ladder {
    float  params[BK_LADDER_NUM_PARAMS];
    double sample_rate;
    /* derived from params */
    double g;          /* one-pole stage coefficient */
    double k;          /* feedback amount */
    double drive;      /* linear input gain, >= 1 */
    int    stages;     /* 2 or 4 */
    /* runtime state */
    double stage[4];
    double fb_delay;
} bk_ladder;

bk_status bk_ladder_init(bk_ladder *f, float sample_rate);
void  bk_ladder_reset(bk_ladder *f);
void  bk_ladder_set_param(bk_ladder *f, int param, float value);
float bk_ladder_get_param(const bk_ladder *f, int param);
float bk_ladder_tick(bk_ladder *f, float in);
void  bk_ladder_process(bk_ladder *f, const float *in, float *out, int frames);

extern const bk_unit_class bk_ladder_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LADDER_H */
