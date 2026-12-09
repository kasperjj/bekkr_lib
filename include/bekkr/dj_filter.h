/*
 * bk_dj_filter — one-knob lowpass/highpass sweep filter, stereo.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic DJ transition tool. One knob: turn it negative for a
 * lowpass that progressively cuts the highs, positive for a highpass
 * that progressively cuts the lows, centre for bypass. Resonance adds
 * emphasis at the cutoff for a more dramatic sweep. Stereo in, stereo
 * out.
 *
 * Topology: one zero-delay-feedback state-variable filter per channel.
 * The cutoff sweeps exponentially between 20 kHz and 50 Hz across each
 * half of the knob. Around centre (|filter| < 0.025) the output is the
 * dry input, but the filters keep running at a transparent setting so
 * re-engaging never pops.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_dj_filter f;
 *   bk_dj_filter_init(&f, 48000.0f);
 *   bk_dj_filter_set_param(&f, BK_DJ_FILTER_FILTER, -0.6f);  // lowpass ~550 Hz
 *   bk_dj_filter_process(&f, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_DJ_FILTER_H
#define BEKKR_DJ_FILTER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_dj_filter_param {
    BK_DJ_FILTER_FILTER = 0,  /* -1 .. 1, default 0: <0 lowpass, >0 highpass */
    BK_DJ_FILTER_RESONANCE,   /* 0 .. 1 (Q 0.7 .. 8), default 0 */
    BK_DJ_FILTER_NUM_PARAMS
} bk_dj_filter_param;

typedef struct bk_dj_filter {
    float  params[BK_DJ_FILTER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double coef[4];   /* k, a1, a2, a3 */
    int    bypass;
    int    lowpass;
    /* state */
    double ic[2][2];  /* [channel] */
} bk_dj_filter;

bk_status bk_dj_filter_init(bk_dj_filter *f, float sample_rate);
void  bk_dj_filter_reset(bk_dj_filter *f);
void  bk_dj_filter_set_param(bk_dj_filter *f, int param, float value);
float bk_dj_filter_get_param(const bk_dj_filter *f, int param);
/* One stereo frame, in place. */
void  bk_dj_filter_tick(bk_dj_filter *f, float *l, float *r);
void  bk_dj_filter_process(bk_dj_filter *f, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_dj_filter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_DJ_FILTER_H */
