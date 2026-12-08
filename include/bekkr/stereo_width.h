/*
 * bk_stereo_width — mid/side stereo width with mono bass and air.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A stereo image tool for buses and the master. Width scales the side
 * signal from mono (0) through unchanged (1) to exaggerated (2). Mono
 * bass folds low-frequency side content into the middle for a tight,
 * club-safe low end; air boosts only the high side content, for sparkly
 * width without spreading the body of the mix. The mid signal is never
 * touched. It can only reshape stereo that exists; to create width from
 * mono, use bk_stereo_spread. Stereo in, stereo out.
 *
 * Topology: L/R → mid (L+R)/2 and side (L−R)/2. On the side only:
 * subtract a one-pole lowpass (cutoff 0..250 Hz, scaled with mono bass),
 * add a 5 kHz one-pole highpass times 1.5·air, multiply by width. Then
 * back to L/R and blend with the dry signal.
 *
 * Example:
 *   bk_stereo_width w;
 *   bk_stereo_width_init(&w, 48000.0f);
 *   bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_BASS_MONO, 1.0f);
 *   bk_stereo_width_set_param(&w, BK_STEREO_WIDTH_WIDTH, 1.3f);
 *   bk_stereo_width_process(&w, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_STEREO_WIDTH_H
#define BEKKR_STEREO_WIDTH_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_stereo_width_param {
    BK_STEREO_WIDTH_WIDTH = 0,  /* 0 (mono) .. 2, default 1 (unchanged) */
    BK_STEREO_WIDTH_BASS_MONO,  /* 0 .. 1, default 0 */
    BK_STEREO_WIDTH_AIR,        /* 0 .. 1, default 0 */
    BK_STEREO_WIDTH_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_STEREO_WIDTH_NUM_PARAMS
} bk_stereo_width_param;

typedef struct bk_stereo_width {
    float  params[BK_STEREO_WIDTH_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double bass_alpha;   /* lowpass pole; 1 freezes it at bass mono 0 */
    double air_alpha;    /* highpass pole */
    /* state */
    double side_lp;
    double hp_x, hp_y;
} bk_stereo_width;

bk_status bk_stereo_width_init(bk_stereo_width *w, float sample_rate);
void  bk_stereo_width_reset(bk_stereo_width *w);
void  bk_stereo_width_set_param(bk_stereo_width *w, int param, float value);
float bk_stereo_width_get_param(const bk_stereo_width *w, int param);
/* One stereo frame, in place. */
void  bk_stereo_width_tick(bk_stereo_width *w, float *l, float *r);
void  bk_stereo_width_process(bk_stereo_width *w, const float *in_l, const float *in_r,
                              float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_stereo_width_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_STEREO_WIDTH_H */
