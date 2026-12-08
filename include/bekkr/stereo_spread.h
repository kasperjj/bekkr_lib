/*
 * bk_stereo_spread — mono-compatible pseudo-stereo widener.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Turns mono into stereo. Width tools that scale the side signal can
 * only widen stereo that already exists; this one creates it. Frequency
 * regions are placed alternately wider, the way natural stereo sits,
 * without chorus wobble, reverb tail or echo. And it folds back to mono
 * exactly: the added width cancels to nothing when L and R are summed,
 * so it can never cost you the mix on phones and club systems. Use it
 * on mono synths, centered sub-mixes, or a whole master that sounds
 * narrow. Stereo in, stereo out.
 *
 * Topology: the mid signal (L+R)/2 feeds two chains of three allpasses
 * with different, mutually detuned lengths (2 to 17 ms depending on
 * size). Half their difference is a synthetic side signal with a comb-
 * like magnitude across frequency. A one-pole highpass ("bass")
 * removes it from the low end, and it is added to L and subtracted from
 * R. Existing mid and side pass untouched.
 *
 * Memory: the allpass lines live in memory you provide; ask
 * bk_stereo_spread_memory_size() for the size at your sample rate
 * (18 KB at 44.1 kHz).
 *
 * References:
 *   M. R. Schroeder, "An artificial stereophonic effect obtained from a
 *   single audio signal", J. Audio Eng. Soc. 6, 1958.
 *   R. Orban, "A rational technique for synthesizing pseudo-stereo from
 *   monophonic sources", J. Audio Eng. Soc. 18, 1970.
 *
 * Example:
 *   size_t size = bk_stereo_spread_memory_size(48000.0f);
 *   bk_stereo_spread s;
 *   bk_stereo_spread_init(&s, 48000.0f, malloc(size), size);
 *   bk_stereo_spread_set_param(&s, BK_STEREO_SPREAD_AMOUNT, 0.8f);
 *   bk_stereo_spread_process(&s, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_STEREO_SPREAD_H
#define BEKKR_STEREO_SPREAD_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_stereo_spread_param {
    BK_STEREO_SPREAD_AMOUNT = 0,  /* 0 .. 1, default 0.5 */
    BK_STEREO_SPREAD_SIZE,        /* 0 .. 1, default 0.35: tight .. roomy */
    BK_STEREO_SPREAD_BASS,        /* Hz, 0 .. 500, default 200: keep mono below */
    BK_STEREO_SPREAD_NUM_PARAMS
} bk_stereo_spread_param;

#define BK_STEREO_SPREAD_STAGES 3

/* One allpass delay line. Private. */
typedef struct bk_stereo_spread_line {
    float *buf;
    int    pos;
} bk_stereo_spread_line;

typedef struct bk_stereo_spread {
    float  params[BK_STEREO_SPREAD_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double gain;
    double len[2][BK_STEREO_SPREAD_STAGES];   /* allpass delays, samples */
    double bass_coef;
    /* state */
    bk_stereo_spread_line lines[2][BK_STEREO_SPREAD_STAGES];
    int    line_len;
    double bass_lp;
} bk_stereo_spread;

size_t bk_stereo_spread_memory_size(float sample_rate);
bk_status bk_stereo_spread_init(bk_stereo_spread *s, float sample_rate, void *memory,
                                size_t memory_size);
void  bk_stereo_spread_reset(bk_stereo_spread *s);
void  bk_stereo_spread_set_param(bk_stereo_spread *s, int param, float value);
float bk_stereo_spread_get_param(const bk_stereo_spread *s, int param);
/* One stereo frame, in place. */
void  bk_stereo_spread_tick(bk_stereo_spread *s, float *l, float *r);
void  bk_stereo_spread_process(bk_stereo_spread *s, const float *in_l, const float *in_r,
                               float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_stereo_spread_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_STEREO_SPREAD_H */
