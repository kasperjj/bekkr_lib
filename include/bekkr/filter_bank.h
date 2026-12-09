/*
 * bk_filter_bank — eight fixed octave-spaced resonant bandpasses.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Eight parallel resonant bandpasses an octave apart (80, 160, 320,
 * 640, 1280, 2560, 5120 and 10240 Hz), each with its own gain. Route a
 * different LFO or envelope to each band for shifting spectral
 * textures, or set a static curve for a resonant, hollowed-out colour.
 * Q sets how narrow and ringing the bands are; emphasis is the overall
 * wet level. Mono in, mono out (fully wet).
 *
 * Topology: eight zero-delay-feedback state-variable bandpasses in
 * parallel, each normalised by its Q (unity peak gain) and scaled by
 * its band gain, summed and scaled by the emphasis gain.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_filter_bank fb;
 *   bk_filter_bank_init(&fb, 48000.0f);
 *   bk_filter_bank_set_param(&fb, BK_FILTER_BANK_BAND1, 0.0f);  // drop 80 Hz
 *   bk_filter_bank_set_param(&fb, BK_FILTER_BANK_BAND6, 1.0f);  // ring 2560 Hz
 *   bk_filter_bank_process(&fb, buf, buf, n);
 */
#ifndef BEKKR_FILTER_BANK_H
#define BEKKR_FILTER_BANK_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_filter_bank_param {
    BK_FILTER_BANK_BAND1 = 0,  /* 0 .. 1, default 0.5: gain of the 80 Hz band */
    BK_FILTER_BANK_BAND2,      /* 160 Hz */
    BK_FILTER_BANK_BAND3,      /* 320 Hz */
    BK_FILTER_BANK_BAND4,      /* 640 Hz */
    BK_FILTER_BANK_BAND5,      /* 1280 Hz */
    BK_FILTER_BANK_BAND6,      /* 2560 Hz */
    BK_FILTER_BANK_BAND7,      /* 5120 Hz */
    BK_FILTER_BANK_BAND8,      /* 10240 Hz */
    BK_FILTER_BANK_Q,          /* 2 .. 20, default 11 */
    BK_FILTER_BANK_EMPHASIS,   /* 0 .. 1 (output gain 0.3 .. 2), default 0.5 */
    BK_FILTER_BANK_NUM_PARAMS
} bk_filter_bank_param;

#define BK_FILTER_BANK_BANDS 8

typedef struct bk_filter_bank {
    float  params[BK_FILTER_BANK_NUM_PARAMS];
    double sample_rate;
    double g[BK_FILTER_BANK_BANDS];         /* tan(pi·f/sr), fixed per rate */
    double coef[BK_FILTER_BANK_BANDS][4];   /* k, a1, a2, a3 */
    double ic[BK_FILTER_BANK_BANDS][2];
} bk_filter_bank;

bk_status bk_filter_bank_init(bk_filter_bank *f, float sample_rate);
void  bk_filter_bank_reset(bk_filter_bank *f);
void  bk_filter_bank_set_param(bk_filter_bank *f, int param, float value);
float bk_filter_bank_get_param(const bk_filter_bank *f, int param);
float bk_filter_bank_tick(bk_filter_bank *f, float in);
void  bk_filter_bank_process(bk_filter_bank *f, const float *in, float *out, int frames);

/* Centre frequency of band `i` (0 .. 7) in Hz. */
float bk_filter_bank_band_frequency(int i);

extern const bk_unit_class bk_filter_bank_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FILTER_BANK_H */
