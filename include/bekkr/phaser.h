/*
 * bk_phaser — analog-style allpass phaser with nonlinear feedback.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Swooshing notches sweeping through the harmonics: smoother and
 * hollower than a flanger's metallic comb. Modulate the sweep with a
 * slow LFO for the classic swirl. More stages give a thicker notch
 * pattern (4 subtle, 10 deep), feedback sharpens the peaks toward a
 * vowel-like resonance, and mix at 0.5 is where the notches are
 * deepest: the effect is the interference between dry and wet. Mono in,
 * mono out. There is no internal LFO; sweep is the modulation input.
 *
 * Topology: input minus tanh-saturated feedback of the previous output
 * → 4 to 10 first-order allpass stages. Each stage has its own corner
 * frequency range (spread like analog phaser stages); sweep moves every
 * stage exponentially through its range.
 *
 * Example:
 *   bk_phaser p;
 *   bk_phaser_init(&p, 48000.0f);
 *   for (int i = 0; i < n; i++) {
 *       bk_phaser_set_param(&p, BK_PHASER_SWEEP, 0.5f + 0.4f * lfo[i]);
 *       buf[i] = bk_phaser_tick(&p, buf[i]);
 *   }
 */
#ifndef BEKKR_PHASER_H
#define BEKKR_PHASER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_phaser_param {
    BK_PHASER_STAGES = 0,  /* enum bk_phaser_stages, default 6 stages */
    BK_PHASER_SWEEP,       /* 0 .. 1, default 0.504: notch position */
    BK_PHASER_FEEDBACK,    /* 0 .. 0.95, default 0.5 */
    BK_PHASER_MIX,         /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_PHASER_NUM_PARAMS
} bk_phaser_param;

typedef enum bk_phaser_stages {
    BK_PHASER_4_STAGES = 0,
    BK_PHASER_6_STAGES,
    BK_PHASER_8_STAGES,
    BK_PHASER_10_STAGES
} bk_phaser_stages;

#define BK_PHASER_MAX_STAGES 10

typedef struct bk_phaser {
    float  params[BK_PHASER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double coef[BK_PHASER_MAX_STAGES];
    int    num_stages;
    /* state */
    double ap[BK_PHASER_MAX_STAGES];
    double fb;
} bk_phaser;

bk_status bk_phaser_init(bk_phaser *p, float sample_rate);
void  bk_phaser_reset(bk_phaser *p);
void  bk_phaser_set_param(bk_phaser *p, int param, float value);
float bk_phaser_get_param(const bk_phaser *p, int param);
float bk_phaser_tick(bk_phaser *p, float in);
void  bk_phaser_process(bk_phaser *p, const float *in, float *out, int frames);

extern const bk_unit_class bk_phaser_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PHASER_H */
