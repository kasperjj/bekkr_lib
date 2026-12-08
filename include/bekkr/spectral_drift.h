/*
 * bk_spectral_drift — slow auto-panning across the spectrum.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Slow stereo motion across the spectrum: different frequency regions
 * wander left and right independently, so the mix breathes side to side
 * without anything obviously panning. Eight octave bands each ride the
 * same slow wave at a different point in its cycle, so the wave rolls
 * through the spectrum; a per-band amount sets how far each one swings
 * (keep the low bands at 0 for a stable floor). Rate runs from a
 * three-minute drift to a two-second sweep. Made for ambient material
 * and long pads. Stereo in (summed to mono), stereo out.
 *
 * Topology: eight state-variable bandpasses (Q 1.5) at 80 Hz · 2^n,
 * n = 0..7. One sine LFO; band n reads it n/8 of a cycle later and
 * equal-power pans its band by that value times its amount. What the
 * bands miss (mono − Σ bands) is added back in the center at -3 dB so
 * the full mix keeps its lows and highs.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012 (the
 *   topology-preserving state-variable bandpass).
 *
 * Example:
 *   bk_spectral_drift d;
 *   bk_spectral_drift_init(&d, 48000.0f);
 *   bk_spectral_drift_set_param(&d, BK_SPECTRAL_DRIFT_BAND1, 0.0f);
 *   bk_spectral_drift_set_param(&d, BK_SPECTRAL_DRIFT_RATE, 0.02f);
 *   bk_spectral_drift_process(&d, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_SPECTRAL_DRIFT_H
#define BEKKR_SPECTRAL_DRIFT_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_SPECTRAL_DRIFT_BANDS 8

typedef enum bk_spectral_drift_param {
    BK_SPECTRAL_DRIFT_BAND1 = 0,  /* 0 .. 1, default 0.5: swing of the 80 Hz band */
    BK_SPECTRAL_DRIFT_BAND2,      /* 160 Hz */
    BK_SPECTRAL_DRIFT_BAND3,      /* 320 Hz */
    BK_SPECTRAL_DRIFT_BAND4,      /* 640 Hz */
    BK_SPECTRAL_DRIFT_BAND5,      /* 1.28 kHz */
    BK_SPECTRAL_DRIFT_BAND6,      /* 2.56 kHz */
    BK_SPECTRAL_DRIFT_BAND7,      /* 5.12 kHz */
    BK_SPECTRAL_DRIFT_BAND8,      /* 10.24 kHz */
    BK_SPECTRAL_DRIFT_RATE,       /* Hz, 0.005 .. 0.5, default 0.05 */
    BK_SPECTRAL_DRIFT_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_SPECTRAL_DRIFT_NUM_PARAMS
} bk_spectral_drift_param;

typedef struct bk_spectral_drift {
    float  params[BK_SPECTRAL_DRIFT_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double a1[BK_SPECTRAL_DRIFT_BANDS], a2[BK_SPECTRAL_DRIFT_BANDS], a3[BK_SPECTRAL_DRIFT_BANDS];
    double phase_inc;
    /* state */
    double ic1[BK_SPECTRAL_DRIFT_BANDS], ic2[BK_SPECTRAL_DRIFT_BANDS];
    double phase;
} bk_spectral_drift;

bk_status bk_spectral_drift_init(bk_spectral_drift *d, float sample_rate);
void  bk_spectral_drift_reset(bk_spectral_drift *d);
void  bk_spectral_drift_set_param(bk_spectral_drift *d, int param, float value);
float bk_spectral_drift_get_param(const bk_spectral_drift *d, int param);
/* One stereo frame, in place. */
void  bk_spectral_drift_tick(bk_spectral_drift *d, float *l, float *r);
void  bk_spectral_drift_process(bk_spectral_drift *d, const float *in_l, const float *in_r,
                                float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_spectral_drift_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SPECTRAL_DRIFT_H */
