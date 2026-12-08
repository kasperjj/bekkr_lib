/*
 * bk_multiband_imager — three-band stereo width.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Stereo width set separately for lows, mids and highs. The classic
 * mastering move: make the lows mono for a solid, phone- and club-safe
 * bottom end, leave the mids natural, and push the highs wider for
 * openness. Stereo in, stereo out.
 *
 * Topology: fourth-order Linkwitz-Riley crossovers at 200 Hz and 2 kHz
 * (each two cascaded second-order Butterworth sections; the 2 kHz split
 * is done first). Each band is decoded to mid/side, its side scaled by
 * that band's width, and re-encoded; the bands are summed. With all
 * widths at 1 the output is the input through the crossovers' allpass
 * phase response, at unity gain.
 *
 * References:
 *   S. H. Linkwitz, "Active crossover networks for noncoincident
 *   drivers", J. Audio Eng. Soc. 24(1), 1976.
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients".
 *
 * Example:
 *   bk_multiband_imager m;
 *   bk_multiband_imager_init(&m, 48000.0f);
 *   bk_multiband_imager_set_param(&m, BK_MULTIBAND_IMAGER_WIDTH_LOW, 0.0f);
 *   bk_multiband_imager_set_param(&m, BK_MULTIBAND_IMAGER_WIDTH_HIGH, 1.4f);
 *   bk_multiband_imager_process(&m, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_MULTIBAND_IMAGER_H
#define BEKKR_MULTIBAND_IMAGER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_multiband_imager_param {
    BK_MULTIBAND_IMAGER_WIDTH_LOW = 0,  /* 0 (mono) .. 2, default 1: below 200 Hz */
    BK_MULTIBAND_IMAGER_WIDTH_MID,      /* 0 .. 2, default 1: 200 Hz .. 2 kHz */
    BK_MULTIBAND_IMAGER_WIDTH_HIGH,     /* 0 .. 2, default 1: above 2 kHz */
    BK_MULTIBAND_IMAGER_NUM_PARAMS
} bk_multiband_imager_param;

/* Biquad coefficients. Private. */
typedef struct bk_multiband_imager_biquad {
    double b0, b1, b2, a1, a2;
} bk_multiband_imager_biquad;

typedef struct bk_multiband_imager {
    float  params[BK_MULTIBAND_IMAGER_NUM_PARAMS];
    double sample_rate;
    /* derived: LP/HP at 2 kHz, LP/HP at 200 Hz */
    bk_multiband_imager_biquad coef[4];
    /* state: [filter][section][channel][x1 x2 y1 y2] */
    double state[4][2][2][4];
} bk_multiband_imager;

bk_status bk_multiband_imager_init(bk_multiband_imager *m, float sample_rate);
void  bk_multiband_imager_reset(bk_multiband_imager *m);
void  bk_multiband_imager_set_param(bk_multiband_imager *m, int param, float value);
float bk_multiband_imager_get_param(const bk_multiband_imager *m, int param);
/* One stereo frame, in place. */
void  bk_multiband_imager_tick(bk_multiband_imager *m, float *l, float *r);
void  bk_multiband_imager_process(bk_multiband_imager *m, const float *in_l,
                                  const float *in_r, float *out_l, float *out_r,
                                  int frames);

extern const bk_unit_class bk_multiband_imager_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MULTIBAND_IMAGER_H */
