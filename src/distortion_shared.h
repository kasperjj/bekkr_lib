/*
 * Private helpers shared by the distortion batch (bus_drive, bus_color,
 * air_exciter, distort, bitcrusher). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_DISTORTION_SHARED_H
#define BEKKR_DISTORTION_SHARED_H

#include "internal.h"

/* ── 2× oversampled tanh ──────────────────────────────────────────────
 *
 * Hermite-midpoint upsample, tanh on both subsamples, Butterworth
 * decimation lowpass at the doubled rate, keep the second output.
 * Folded-back alias harmonics drop dramatically compared with running
 * tanh at the base rate. Costs one sample of latency: callers that mix
 * with dry delay the dry path by one sample.
 *
 * The decimation lowpass sits at 18 kHz (voiced at 44.1 kHz, i.e.
 * 88.2 kHz oversampled). Below 44.1 kHz it moves down proportionally so
 * it stays under the base-rate Nyquist. */

/* Decimation lowpass coefficients: c[0..4] = b0, b1, b2, a1, a2. */
static inline void bk_os_tanh_coef(double c[5], double sample_rate) {
    double fc = 18000.0;
    double fc_max = 18000.0 * sample_rate / BK_REF_RATE;
    if (fc > fc_max) fc = fc_max;
    /* RBJ cookbook lowpass, Q = 1/sqrt(2), at 2 × sample_rate. */
    double omega = 2.0 * BK_PI * fc / (2.0 * sample_rate);
    double cs = cos(omega), sn = sin(omega);
    double alpha = sn / (2.0 * 0.7071067811865476);
    double a0 = 1.0 + alpha;
    c[0] = ((1.0 - cs) / 2.0) / a0;
    c[1] = (1.0 - cs) / a0;
    c[2] = ((1.0 - cs) / 2.0) / a0;
    c[3] = (-2.0 * cs) / a0;
    c[4] = (1.0 - alpha) / a0;
}

/* y = LP2x[(tanh(x·g + bias) − tb) · inorm]. tb = tanh(bias); inorm
 * picks the normalization (peak or small-signal unity). Per-channel
 * state: hist[3] input history (newest first), lp[2] lowpass state. */
static inline double bk_os_tanh(const double c[5], double hist[3], double lp[2],
                                double x, double g, double bias,
                                double tb, double inorm) {
    double p0 = hist[2], p1 = hist[1], p2 = hist[0];
    double sub[2] = { (-p0 + 9.0*p1 + 9.0*p2 - x) / 16.0, p2 };
    hist[2] = p1; hist[1] = p2; hist[0] = x;
    double y = 0.0;
    for (int k = 0; k < 2; k++) {
        double s = (tanh(sub[k] * g + bias) - tb) * inorm;
        double v1 = lp[0], v2 = lp[1];
        y = c[0] * s + v1;
        lp[0] = c[1] * s - c[3] * y + v2;
        lp[1] = c[2] * s - c[4] * y;
    }
    return y;
}

/* ── Sample-and-hold clock ────────────────────────────────────────────
 *
 * Returns 1 when a new value should be captured. `period` is the hold
 * length in samples (>= 1, may be fractional: the remainder carries so
 * the average rate is exact). With an integer period this is exactly a
 * "hold N samples" counter. `*pos` starts at 0 (capture on the first
 * sample). */
static inline int bk_hold_due(double *pos, double period) {
    int due = 0;
    if (*pos <= 0.0) {
        *pos += period;
        due = 1;
    }
    *pos -= 1.0;
    return due;
}

#endif /* BEKKR_DISTORTION_SHARED_H */
