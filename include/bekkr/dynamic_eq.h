/*
 * bk_dynamic_eq — single-band dynamic EQ cut for a stereo bus.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * An EQ cut that only happens while it's needed: pick a frequency
 * region and it dips only when that region gets too loud, leaving it
 * untouched the rest of the time. Narrow Q around 6 kHz with fast speed
 * de-esses; a medium Q at 200-400 Hz tames a boomy resonance only on the
 * hits that boom; a wide Q at 2-4 kHz softens harshness without dulling
 * the whole mix. Stereo in, stereo out.
 *
 * Topology: a constant-peak bandpass at the chosen frequency and Q feeds
 * a stereo-linked peak detector (attack/release one-poles) and a 6 dB
 * soft-knee compressor curve; the resulting gain reduction becomes the
 * (negative) gain of a peaking EQ at the same frequency and Q applied to
 * the signal, recomputed every sample.
 *
 * References:
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients" (bandpass and peaking EQ).
 *   D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range
 *   Compressor Design—A Tutorial and Analysis", J. Audio Eng. Soc.
 *   60(6), 2012.
 *
 * Example (de-esser):
 *   bk_dynamic_eq e;
 *   bk_dynamic_eq_init(&e, 48000.0f);
 *   bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_FREQUENCY, 6500.0f);
 *   bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_Q, 4.0f);
 *   bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_SPEED, 0.9f);
 *   bk_dynamic_eq_process(&e, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_DYNAMIC_EQ_H
#define BEKKR_DYNAMIC_EQ_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_dynamic_eq_param {
    BK_DYNAMIC_EQ_FREQUENCY = 0,  /* Hz, 50 .. 15000, default ~1532 */
    BK_DYNAMIC_EQ_Q,              /* 0.3 .. 6, default 2.58 */
    BK_DYNAMIC_EQ_THRESHOLD,      /* dB, -30 .. 0, default -7.5 (band level) */
    BK_DYNAMIC_EQ_RATIO,          /* 1.5 .. 10, default 4.05 */
    BK_DYNAMIC_EQ_SPEED,          /* 0 .. 1 (slow .. fast), default 0.6 */
    BK_DYNAMIC_EQ_NUM_PARAMS
} bk_dynamic_eq_param;

typedef struct bk_dynamic_eq {
    float  params[BK_DYNAMIC_EQ_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double atk_coef, rel_coef;
    double cos_w, alpha;            /* shared by both biquads */
    double bp[5];                   /* b0 b1 b2 a1 a2 */
    /* runtime state: biquad state per channel */
    double bp_state[2][2];
    double pk_state[2][2];
    double env;
    double gr_db;
    bk_gr_meter gr_meter;      /* gain reduction, see the class meter hook */
} bk_dynamic_eq;

bk_status bk_dynamic_eq_init(bk_dynamic_eq *e, float sample_rate);
void  bk_dynamic_eq_reset(bk_dynamic_eq *e);
void  bk_dynamic_eq_set_param(bk_dynamic_eq *e, int param, float value);
float bk_dynamic_eq_get_param(const bk_dynamic_eq *e, int param);
/* Depth of the cut on the most recent sample, dB (>= 0). */
float bk_dynamic_eq_get_gain_reduction_db(const bk_dynamic_eq *e);
void  bk_dynamic_eq_tick(bk_dynamic_eq *e, float *l, float *r);
void  bk_dynamic_eq_process(bk_dynamic_eq *e, const float *in_l, const float *in_r,
                            float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_dynamic_eq_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_DYNAMIC_EQ_H */
