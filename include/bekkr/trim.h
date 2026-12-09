/*
 * bk_trim — output gain and stereo balance.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A clean utility stage: ±12 dB of gain plus a linear balance control.
 * Put it near the end of a master chain, before the limiter, to push
 * more level into it for extra density or to tame the output. Balance
 * at the center passes both channels at unity; moving it toward one
 * side turns the other down (no center dip). Stateless. Stereo in,
 * stereo out.
 *
 * Example:
 *   bk_trim t;
 *   bk_trim_init(&t, 48000.0f);
 *   bk_trim_set_param(&t, BK_TRIM_GAIN, -3.0f);
 *   bk_trim_process(&t, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_TRIM_H
#define BEKKR_TRIM_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_trim_param {
    BK_TRIM_GAIN = 0,  /* dB, -12 .. 12, default 0 */
    BK_TRIM_BALANCE,   /* -1 (left only) .. 1 (right only), default 0 */
    BK_TRIM_NUM_PARAMS
} bk_trim_param;

typedef struct bk_trim {
    float  params[BK_TRIM_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double gain;             /* linear gain from the gain param */
    double gain_l, gain_r;
} bk_trim;

bk_status bk_trim_init(bk_trim *t, float sample_rate);
void  bk_trim_reset(bk_trim *t);
void  bk_trim_set_param(bk_trim *t, int param, float value);
float bk_trim_get_param(const bk_trim *t, int param);
void  bk_trim_tick(bk_trim *t, float *l, float *r);
void  bk_trim_process(bk_trim *t, const float *in_l, const float *in_r,
                      float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_trim_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TRIM_H */
