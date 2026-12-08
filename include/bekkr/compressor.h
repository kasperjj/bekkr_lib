/*
 * bk_compressor — soft-knee compressor for a single voice or track.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Evens out one sound's dynamics before it meets the mix. Threshold sets
 * where it starts working, ratio how hard, attack lets transients punch
 * through (slow) or pins them (fast), release sets the recovery. The
 * 6 dB soft knee fades the compression in rather than grabbing, and a
 * gentle static makeup gain keeps the level roughly steady as you push
 * threshold and ratio. Use it as the spot treatment on one voice; for
 * holding a whole mix together, see bk_glue_compressor. Mono in, mono out.
 *
 * Topology: feed-forward. A peak follower with separate attack and
 * release one-poles tracks |input|; a soft-knee static curve in the dB
 * domain turns it into gain reduction; makeup gain is 40% of the
 * reduction a full-scale signal would see.
 *
 * References:
 *   D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range
 *   Compressor Design—A Tutorial and Analysis", J. Audio Eng. Soc.
 *   60(6), 2012.
 *
 * Example:
 *   bk_compressor c;
 *   bk_compressor_init(&c, 48000.0f);
 *   bk_compressor_set_param(&c, BK_COMPRESSOR_THRESHOLD, -18.0f);
 *   bk_compressor_set_param(&c, BK_COMPRESSOR_RATIO, 4.0f);
 *   bk_compressor_process(&c, buf, buf, n);    // in place
 */
#ifndef BEKKR_COMPRESSOR_H
#define BEKKR_COMPRESSOR_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_compressor_param {
    BK_COMPRESSOR_THRESHOLD = 0,  /* dB, -40 .. 0, default -3.1 */
    BK_COMPRESSOR_RATIO,          /* 1 .. 20, default 4 */
    BK_COMPRESSOR_ATTACK,         /* s, 0.0001 .. 0.05, default ~0.0046 */
    BK_COMPRESSOR_RELEASE,        /* s, 0.01 .. 1, default 0.4 */
    BK_COMPRESSOR_NUM_PARAMS
} bk_compressor_param;

typedef struct bk_compressor {
    float  params[BK_COMPRESSOR_NUM_PARAMS];
    double sample_rate;
    /* derived from params */
    double thr_db;
    double ratio;
    double atk_coef, rel_coef;
    double makeup_db;
    /* runtime state */
    double env;
    bk_gr_meter gr_meter;      /* gain reduction, see the class meter hook */
} bk_compressor;

bk_status bk_compressor_init(bk_compressor *c, float sample_rate);
void  bk_compressor_reset(bk_compressor *c);
void  bk_compressor_set_param(bk_compressor *c, int param, float value);
float bk_compressor_get_param(const bk_compressor *c, int param);
float bk_compressor_tick(bk_compressor *c, float in);
void  bk_compressor_process(bk_compressor *c, const float *in, float *out, int frames);

extern const bk_unit_class bk_compressor_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_COMPRESSOR_H */
