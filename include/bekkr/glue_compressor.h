/*
 * bk_glue_compressor — stereo bus compressor with a touch of saturation.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Makes a mix sound like one thing instead of parts. Bass is kept out of
 * the detector, so the kick won't pump the whole mix. Threshold sets
 * where it starts working, ratio how hard (1.5:1 gentle cohesion up to
 * 10:1 squash), speed glides from a slow, blooming optical-style
 * response to a fast, pinching one, and mix blends in parallel: keep it
 * partial for weight that doesn't flatten transients. Pushing it harder
 * also adds a little transformer-style warmth. Made for the master or a
 * group bus. Stereo in, stereo out.
 *
 * Topology: feed-forward, stereo-linked. The detector takes the peak of
 * both channels after an 80 Hz one-pole highpass, smoothed by attack and
 * release one-poles; a 6 dB soft-knee curve gives the gain reduction.
 * The reduced signal goes through a gently biased tanh whose drive grows
 * with gain reduction (small-signal unity gain), then a static makeup of
 * 40% of the full-scale reduction, then the dry/wet blend.
 *
 * References:
 *   D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range
 *   Compressor Design—A Tutorial and Analysis", J. Audio Eng. Soc.
 *   60(6), 2012.
 *
 * Example:
 *   bk_glue_compressor g;
 *   bk_glue_compressor_init(&g, 48000.0f);
 *   bk_glue_compressor_set_param(&g, BK_GLUE_COMPRESSOR_THRESHOLD, -15.0f);
 *   bk_glue_compressor_process(&g, in_l, in_r, out_l, out_r, n);
 *   float gr = bk_glue_compressor_get_gain_reduction_db(&g);   // meter
 */
#ifndef BEKKR_GLUE_COMPRESSOR_H
#define BEKKR_GLUE_COMPRESSOR_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_glue_compressor_param {
    BK_GLUE_COMPRESSOR_THRESHOLD = 0,  /* dB, -30 .. 0, default -9.9 */
    BK_GLUE_COMPRESSOR_RATIO,          /* 1.5 .. 10, default 3.2 */
    BK_GLUE_COMPRESSOR_SPEED,          /* 0 .. 1 (slow .. fast), default 0.3 */
    BK_GLUE_COMPRESSOR_MIX,            /* 0 .. 1 (dry .. wet), default 1 */
    BK_GLUE_COMPRESSOR_SIDECHAIN,      /* enum bk_glue_compressor_sidechain, default self */
    BK_GLUE_COMPRESSOR_NUM_PARAMS
} bk_glue_compressor_param;

typedef enum bk_glue_compressor_sidechain {
    BK_GLUE_COMPRESSOR_SIDECHAIN_SELF = 0,   /* detect from the signal */
    BK_GLUE_COMPRESSOR_SIDECHAIN_KEY         /* detect from the key inputs */
} bk_glue_compressor_sidechain;

typedef struct bk_glue_compressor {
    float  params[BK_GLUE_COMPRESSOR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double atk_coef, rel_coef;
    double makeup;
    double sc_alpha;
    /* runtime state */
    double env;
    double sc_hp_l, sc_hp_r, sc_x_l, sc_x_r;
    double gr_db;
    bk_gr_meter gr_meter;      /* gain reduction, see the class meter hook */
} bk_glue_compressor;

bk_status bk_glue_compressor_init(bk_glue_compressor *g, float sample_rate);
void  bk_glue_compressor_reset(bk_glue_compressor *g);
void  bk_glue_compressor_set_param(bk_glue_compressor *g, int param, float value);
float bk_glue_compressor_get_param(const bk_glue_compressor *g, int param);
/* Gain reduction applied to the most recent sample, dB (>= 0). */
float bk_glue_compressor_get_gain_reduction_db(const bk_glue_compressor *g);
void  bk_glue_compressor_tick(bk_glue_compressor *g, float *l, float *r);
/* With a stereo key (used when sidechain is key; else ignored). */
void  bk_glue_compressor_tick_key(bk_glue_compressor *g, float *l, float *r,
                                  float key_l, float key_r);
void  bk_glue_compressor_process(bk_glue_compressor *g, const float *in_l, const float *in_r,
                                 float *out_l, float *out_r, int frames);
/* key_l / key_r may be NULL: the signal is its own key. */
void  bk_glue_compressor_process_key(bk_glue_compressor *g, const float *in_l, const float *in_r,
                                     const float *key_l, const float *key_r,
                                     float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_glue_compressor_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_GLUE_COMPRESSOR_H */
