/*
 * Private: saturation and sample-and-hold helpers. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   dsp_os_tanh_coef  decimation lowpass for the 2× oversampled tanh
 *   dsp_os_tanh       2× oversampled, biased, normalised tanh
 *   dsp_hold_due      sample-and-hold clock with fractional period
 */
#ifndef BEKKR_DSP_SATURATE_H
#define BEKKR_DSP_SATURATE_H

#include "dsp_filter.h"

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

/* Decimation lowpass coefficients (DSP_BQ_* layout). */
static inline void dsp_os_tanh_coef(double c[DSP_BQ_NCOEF], double sample_rate) {
    double fc = 18000.0;
    double fc_max = 18000.0 * sample_rate / BK_REF_RATE;
    if (fc > fc_max) fc = fc_max;
    dsp_biquad_make(c, DSP_BQ_LOWPASS, fc, DSP_BUTTERWORTH_Q, 0.0, 2.0 * sample_rate);
}

/* y = LP2x[(tanh(x·g + bias) − tb) · inorm]. tb = tanh(bias); inorm
 * picks the normalization (peak or small-signal unity). Per-channel
 * state: hist[3] input history (newest first), lp[2] lowpass state. */
static inline double dsp_os_tanh(const double c[DSP_BQ_NCOEF], double hist[3], double lp[2],
                                 double x, double g, double bias, double tb, double inorm) {
    double p0 = hist[2], p1 = hist[1], p2 = hist[0];
    double sub[2] = { (-p0 + 9.0 * p1 + 9.0 * p2 - x) / 16.0, p2 };
    hist[2] = p1; hist[1] = p2; hist[0] = x;
    double y = 0.0;
    for (int k = 0; k < 2; k++)
        y = dsp_biquad_tick(c, lp, (tanh(sub[k] * g + bias) - tb) * inorm);
    return y;
}

/* ── Sample-and-hold clock ────────────────────────────────────────────
 *
 * Returns 1 when a new value should be captured. `period` is the hold
 * length in samples (>= 1, may be fractional: the remainder carries so
 * the average rate is exact). With an integer period this is exactly a
 * "hold N samples" counter. `*pos` starts at 0 (capture on the first
 * sample). */
static inline int dsp_hold_due(double *pos, double period) {
    int due = 0;
    if (*pos <= 0.0) {
        *pos += period;
        due = 1;
    }
    *pos -= 1.0;
    return due;
}

#endif /* BEKKR_DSP_SATURATE_H */
