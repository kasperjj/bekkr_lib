/*
 * BS.1770 K-weighting: a +4 dB high shelf around 1.68 kHz and a ~38 Hz
 * second-order highpass (the standard's analogue prototypes, bilinear-
 * transformed so they hold at any sample rate). Internal.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_DSP_KWEIGHT_H
#define BEKKR_DSP_KWEIGHT_H

#include <math.h>

#include "internal.h"
#include "dsp_filter.h"

static inline void dsp_kweight_coeffs(double sr, double pre[DSP_BQ_NCOEF], double rlb[DSP_BQ_NCOEF]) {
    double f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
    double k = tan(BK_PI * f0 / sr);
    double vh = pow(10.0, g / 20.0);
    double vb = pow(vh, 0.4996667741545416);
    double a0 = 1.0 + k / q + k * k;
    pre[DSP_BQ_B0] = (vh + vb * k / q + k * k) / a0;
    pre[DSP_BQ_B1] = 2.0 * (k * k - vh) / a0;
    pre[DSP_BQ_B2] = (vh - vb * k / q + k * k) / a0;
    pre[DSP_BQ_A1] = 2.0 * (k * k - 1.0) / a0;
    pre[DSP_BQ_A2] = (1.0 - k / q + k * k) / a0;

    f0 = 38.13547087602444;
    q = 0.5003270373238773;
    k = tan(BK_PI * f0 / sr);
    a0 = 1.0 + k / q + k * k;
    rlb[DSP_BQ_B0] = 1.0;   /* unnormalized numerator, as in the standard */
    rlb[DSP_BQ_B1] = -2.0;
    rlb[DSP_BQ_B2] = 1.0;
    rlb[DSP_BQ_A1] = 2.0 * (k * k - 1.0) / a0;
    rlb[DSP_BQ_A2] = (1.0 - k / q + k * k) / a0;
}

#endif /* BEKKR_DSP_KWEIGHT_H */
