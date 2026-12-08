/*
 * Private helpers shared by the filter batch (svf, parametric_eq,
 * formant_filter, filter_bank, dj_filter, tilt_eq, vocoder, ...).
 * Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_FILTERS_SHARED_H
#define BEKKR_FILTERS_SHARED_H

#include "internal.h"

/* ── Zero-delay-feedback state-variable filter ───────────────────────
 *
 * Linear trapezoidal (TPT) SVF, after V. Zavalishin, "The Art of VA
 * Filter Design", 2012. `g` is
 * tan(pi·fc/sr), `k` is 1/Q. One tick yields the bandpass (v1) and
 * lowpass (v2); highpass is in − k·v1 − v2, notch in − k·v1. */

/* Coefficients live in a caller-owned double[FLT_SVF_NCOEF] and state in a
 * double[2] (ic1, ic2), so public unit structs need no private types. */
enum { FLT_SVF_K = 0, FLT_SVF_A1, FLT_SVF_A2, FLT_SVF_A3, FLT_SVF_NCOEF };

static inline void flt_svf_make(double c[FLT_SVF_NCOEF], double g, double k) {
    c[FLT_SVF_K] = k;
    c[FLT_SVF_A1] = 1.0 / (1.0 + g * (g + k));
    c[FLT_SVF_A2] = g * c[FLT_SVF_A1];
    c[FLT_SVF_A3] = g * c[FLT_SVF_A2];
}

/* Advance one sample; returns band (v1) and low (v2) outputs. */
static inline void flt_svf_tick(const double c[FLT_SVF_NCOEF], double ic[2], double in,
                               double *v1_out, double *v2_out) {
    double v3 = in - ic[1];
    double v1 = c[FLT_SVF_A1] * ic[0] + c[FLT_SVF_A2] * v3;
    double v2 = ic[1] + c[FLT_SVF_A2] * ic[0] + c[FLT_SVF_A3] * v3;
    ic[0] = 2.0 * v1 - ic[0];
    ic[1] = 2.0 * v2 - ic[1];
    *v1_out = v1;
    *v2_out = v2;
}

/* tan(pi·hz/sr) with `hz` limited to `max_frac` of the sample rate, so
 * frequencies voiced for 44.1 kHz stay below Nyquist at low rates. */
static inline double flt_svf_g(double hz, double sample_rate, double max_frac) {
    double lim = max_frac * sample_rate;
    if (hz > lim) hz = lim;
    return tan(BK_PI * hz / sample_rate);
}

/* ── RBJ cookbook biquads ────────────────────────────────────────────
 *
 * R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 * coefficients". Normalised (a0 = 1), run in transposed direct form II. */

typedef enum flt_biquad_kind {
    FLT_BIQUAD_PEAK = 0,
    FLT_BIQUAD_LOW_SHELF = 1,
    FLT_BIQUAD_HIGH_SHELF = 2
} flt_biquad_kind;

/* Coefficients: double[FLT_BQ_NCOEF] = b0, b1, b2, a1, a2. State: double[2]. */
enum { FLT_BQ_B0 = 0, FLT_BQ_B1, FLT_BQ_B2, FLT_BQ_A1, FLT_BQ_A2, FLT_BQ_NCOEF };

static inline void flt_biquad_make(double c[FLT_BQ_NCOEF], flt_biquad_kind kind, double f0,
                                  double q, double gain_db, double sample_rate) {
    double lim = 0.49 * sample_rate;
    if (f0 > lim) f0 = lim;
    double A = pow(10.0, gain_db / 40.0);
    double omega = BK_TWO_PI * f0 / sample_rate;
    double sn = sin(omega), cs = cos(omega);
    double alpha = sn / (2.0 * q);
    double b[3], a[2], a0;
    if (kind == FLT_BIQUAD_PEAK) {
        double aA = alpha * A, aoA = alpha / A;
        b[0] = 1.0 + aA;  b[1] = -2.0 * cs;  b[2] = 1.0 - aA;
        a0   = 1.0 + aoA; a[0] = -2.0 * cs;  a[1] = 1.0 - aoA;
    } else {
        double beta = 2.0 * sqrt(A) * alpha;
        double Ap = A + 1.0, Am = A - 1.0;
        if (kind == FLT_BIQUAD_LOW_SHELF) {
            b[0] = A * (Ap - Am * cs + beta);
            b[1] = 2.0 * A * (Am - Ap * cs);
            b[2] = A * (Ap - Am * cs - beta);
            a0   = Ap + Am * cs + beta;
            a[0] = -2.0 * (Am + Ap * cs);
            a[1] = Ap + Am * cs - beta;
        } else {
            b[0] = A * (Ap + Am * cs + beta);
            b[1] = -2.0 * A * (Am + Ap * cs);
            b[2] = A * (Ap + Am * cs - beta);
            a0   = Ap - Am * cs + beta;
            a[0] = 2.0 * (Am - Ap * cs);
            a[1] = Ap - Am * cs - beta;
        }
    }
    c[FLT_BQ_B0] = b[0] / a0; c[FLT_BQ_B1] = b[1] / a0; c[FLT_BQ_B2] = b[2] / a0;
    c[FLT_BQ_A1] = a[0] / a0; c[FLT_BQ_A2] = a[1] / a0;
}

static inline double flt_biquad_tick(const double c[FLT_BQ_NCOEF], double s[2], double x) {
    double y = c[FLT_BQ_B0] * x + s[0];
    s[0] = c[FLT_BQ_B1] * x - c[FLT_BQ_A1] * y + s[1];
    s[1] = c[FLT_BQ_B2] * x - c[FLT_BQ_A2] * y;
    return y;
}

/* ── Three-band EQ (shared by parametric_eq and parametric_eq_stereo) ─
 *
 * Low shelf at 100 Hz, peaking bell at a swept frequency, high shelf at
 * 8 kHz, all Q 0.7. */

/* coefs: double[3][FLT_BQ_NCOEF] (low, mid, high); state: double[3][2]. */
static inline void flt_eq3_make(double c[3][FLT_BQ_NCOEF], double low_db, double mid_db,
                               double high_db, double mid_hz, double sample_rate) {
    flt_biquad_make(c[0], FLT_BIQUAD_LOW_SHELF, 100.0, 0.7, low_db, sample_rate);
    flt_biquad_make(c[1], FLT_BIQUAD_PEAK, mid_hz, 0.7, mid_db, sample_rate);
    flt_biquad_make(c[2], FLT_BIQUAD_HIGH_SHELF, 8000.0, 0.7, high_db, sample_rate);
}

static inline double flt_eq3_tick(const double c[3][FLT_BQ_NCOEF], double s[3][2], double x) {
    x = flt_biquad_tick(c[0], s[0], x);
    x = flt_biquad_tick(c[1], s[1], x);
    return flt_biquad_tick(c[2], s[2], x);
}

#endif /* BEKKR_FILTERS_SHARED_H */
