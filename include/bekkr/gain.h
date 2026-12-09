/*
 * bk_gain — plain linear gain.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * out = in · gain, nothing else: no curve, no smoothing, no bleed, no
 * saturation. Mono in, mono out, stateless.
 *
 * Use it where a patch needs an exact multiplier: a mixing level, a
 * modulation-depth stage, or an amplitude driven sample by sample from
 * an envelope or LFO (bk_patch_modulate). Because the gain is applied
 * exactly as set, a modulated gain follows its source sample for
 * sample; the flip side is that big jumps set once per block will
 * click, so ramp them yourself or modulate from a smooth source.
 *
 * Compare: bk_vca squares its gain, slews it (fast open, slow close),
 * leaves a -60 dB bleed and can saturate; reach for it to shape notes
 * the analog way. bk_trim is a stereo master-chain stage in dB with a
 * balance control.
 *
 * Example:
 *   bk_gain g;
 *   bk_gain_init(&g, 48000.0f);
 *   bk_gain_set_param(&g, BK_GAIN_GAIN, 0.5f);
 *   bk_gain_process(&g, buf, buf, n);
 */
#ifndef BEKKR_GAIN_H
#define BEKKR_GAIN_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_gain_param {
    BK_GAIN_GAIN = 0,  /* linear multiplier, 0 .. 2, default 1 */
    BK_GAIN_NUM_PARAMS
} bk_gain_param;

typedef struct bk_gain {
    float  params[BK_GAIN_NUM_PARAMS];
    double sample_rate;
} bk_gain;

bk_status bk_gain_init(bk_gain *g, float sample_rate);
void  bk_gain_reset(bk_gain *g);
void  bk_gain_set_param(bk_gain *g, int param, float value);
float bk_gain_get_param(const bk_gain *g, int param);
float bk_gain_tick(bk_gain *g, float in);
void  bk_gain_process(bk_gain *g, const float *in, float *out, int frames);

extern const bk_unit_class bk_gain_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GAIN_H */
