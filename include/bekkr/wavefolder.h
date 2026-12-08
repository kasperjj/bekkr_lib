/*
 * bk_wavefolder — west-coast style wavefolder.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * As the input is driven past ±1 it folds back on itself instead of
 * clipping, generating rich harmonic content of a very different
 * character from saturation or clipping. More drive means more folds
 * and more harmonics. Bias offsets the signal before folding for an
 * asymmetric, hollow, formant-like colour (even harmonics). Smooth
 * blends from hard triangle folding (sharp peaks, harsh) to soft sine
 * folding (rounded, bell-like). Especially good on simple oscillators
 * such as sine and triangle. Mono in, mono out.
 *
 * Topology: gain and DC bias → triangle reflection (repeated until the
 * value is back inside ±1, at most 32 times) crossfaded with
 * sin(π/2 · x) → dry/wet mix. Memoryless. Note that a nonzero bias
 * produces a constant output offset on silence.
 *
 * Example:
 *   bk_wavefolder w;
 *   bk_wavefolder_init(&w, 48000.0f);
 *   bk_wavefolder_set_param(&w, BK_WAVEFOLDER_DRIVE, 12.0f);
 *   bk_wavefolder_set_param(&w, BK_WAVEFOLDER_BIAS, 0.2f);
 *   bk_wavefolder_process(&w, buf, buf, n);
 */
#ifndef BEKKR_WAVEFOLDER_H
#define BEKKR_WAVEFOLDER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_wavefolder_param {
    BK_WAVEFOLDER_DRIVE = 0,  /* dB, 0 .. 16.9 (1× .. 7×), default 8.94 */
    BK_WAVEFOLDER_BIAS,       /* -0.5 .. 0.5, default 0 */
    BK_WAVEFOLDER_SMOOTH,     /* 0 (triangle) .. 1 (sine), default 0.5 */
    BK_WAVEFOLDER_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_WAVEFOLDER_NUM_PARAMS
} bk_wavefolder_param;

typedef struct bk_wavefolder {
    float  params[BK_WAVEFOLDER_NUM_PARAMS];
    double sample_rate;
    double drive;  /* derived linear gain */
} bk_wavefolder;

bk_status bk_wavefolder_init(bk_wavefolder *w, float sample_rate);
void  bk_wavefolder_reset(bk_wavefolder *w);
void  bk_wavefolder_set_param(bk_wavefolder *w, int param, float value);
float bk_wavefolder_get_param(const bk_wavefolder *w, int param);
float bk_wavefolder_tick(bk_wavefolder *w, float in);
void  bk_wavefolder_process(bk_wavefolder *w, const float *in, float *out, int frames);

extern const bk_unit_class bk_wavefolder_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_WAVEFOLDER_H */
