/*
 * bk_distort — aggressive distortion, four ways.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Damage rather than glow. Soft is driven-amp warmth that compresses as
 * it clips; hard is straight clipping, buzzy and aggressive; fold is
 * sine wavefolding, hollow and metallic; crush is bit reduction plus
 * downsampling for digital grit, both getting coarser as drive rises.
 * Mix pulls the wreckage back against the dry signal for parallel grit.
 * Mono in, mono out. Not level-compensated: drive makes it louder up to
 * the clip point.
 *
 * Topology: input gain → one of four memoryless shapers (cubic soft
 * clip, hard clip at ±1, sin() fold, or a quantizer behind a
 * sample-and-hold) → dry/wet mix.
 *
 * Example:
 *   bk_distort d;
 *   bk_distort_init(&d, 48000.0f);
 *   bk_distort_set_param(&d, BK_DISTORT_TYPE, BK_DISTORT_HARD);
 *   bk_distort_set_param(&d, BK_DISTORT_DRIVE, 18.0f);
 *   bk_distort_process(&d, buf, buf, n);
 */
#ifndef BEKKR_DISTORT_H
#define BEKKR_DISTORT_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_distort_param {
    BK_DISTORT_TYPE = 0,  /* enum bk_distort_type, default soft */
    BK_DISTORT_DRIVE,     /* dB, 0 .. 26, default 13.6 */
    BK_DISTORT_MIX,       /* 0 .. 1 (dry .. wet), default 1 */
    BK_DISTORT_NUM_PARAMS
} bk_distort_param;

typedef enum bk_distort_type {
    BK_DISTORT_SOFT = 0,  /* cubic soft clip */
    BK_DISTORT_HARD,      /* hard clip at ±1 */
    BK_DISTORT_FOLD,      /* sine wavefold */
    BK_DISTORT_CRUSH      /* bit reduction + sample-and-hold */
} bk_distort_type;

typedef struct bk_distort {
    float  params[BK_DISTORT_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive;        /* linear gain */
    double hold_period;  /* crush: samples between captures */
    double levels;       /* crush: quantizer steps per unit */
    /* state */
    double hold_pos;
    float  held;
} bk_distort;

bk_status bk_distort_init(bk_distort *d, float sample_rate);
void  bk_distort_reset(bk_distort *d);
void  bk_distort_set_param(bk_distort *d, int param, float value);
float bk_distort_get_param(const bk_distort *d, int param);
float bk_distort_tick(bk_distort *d, float in);
void  bk_distort_process(bk_distort *d, const float *in, float *out, int frames);

extern const bk_unit_class bk_distort_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_DISTORT_H */
