/*
 * bk_formant_filter — two free resonant bandpasses for formant shaping.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Two parallel bandpass resonances at frequencies you set, applied to
 * any signal. More sound design than vowels: sweep the two formants
 * independently with LFOs for non-vocal motion, body resonances,
 * throat-singing-style overtones, or wah/cry effects on any source.
 * Raise q from open to vocal-narrow; mix blends dry and wet. Mono in,
 * mono out.
 *
 * Topology: two zero-delay-feedback state-variable bandpasses in
 * parallel, each normalised by its Q (unity peak gain), summed, then
 * mixed with the dry signal.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_formant_filter f;
 *   bk_formant_filter_init(&f, 48000.0f);
 *   bk_formant_filter_set_param(&f, BK_FORMANT_FILTER_FORMANT1, 700.0f);
 *   bk_formant_filter_set_param(&f, BK_FORMANT_FILTER_FORMANT2, 1200.0f);
 *   bk_formant_filter_process(&f, buf, buf, n);
 */
#ifndef BEKKR_FORMANT_FILTER_H
#define BEKKR_FORMANT_FILTER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_formant_filter_param {
    BK_FORMANT_FILTER_FORMANT1 = 0,  /* Hz, 100 .. 5000, default 466.54 */
    BK_FORMANT_FILTER_FORMANT2,      /* Hz, 100 .. 5000, default 1865.88 */
    BK_FORMANT_FILTER_Q,             /* 5 .. 30, default 17.5 */
    BK_FORMANT_FILTER_MIX,           /* 0 .. 1 (dry .. wet), default 1 */
    BK_FORMANT_FILTER_NUM_PARAMS
} bk_formant_filter_param;

typedef struct bk_formant_filter {
    float  params[BK_FORMANT_FILTER_NUM_PARAMS];
    double sample_rate;
    double coef[2][4];  /* per formant: k, a1, a2, a3 */
    double ic[2][2];
} bk_formant_filter;

bk_status bk_formant_filter_init(bk_formant_filter *f, float sample_rate);
void  bk_formant_filter_reset(bk_formant_filter *f);
void  bk_formant_filter_set_param(bk_formant_filter *f, int param, float value);
float bk_formant_filter_get_param(const bk_formant_filter *f, int param);
float bk_formant_filter_tick(bk_formant_filter *f, float in);
void  bk_formant_filter_process(bk_formant_filter *f, const float *in, float *out, int frames);

extern const bk_unit_class bk_formant_filter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FORMANT_FILTER_H */
