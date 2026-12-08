/*
 * Private: the filter building blocks every unit shares. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Coefficients and state live in caller-owned double arrays, so public
 * unit structs can hold them without private types.
 *
 *   dsp_svf_g          tan(pi·f/sr) prewarp with a Nyquist guard
 *   dsp_svf_make       state-variable filter coefficients from g and k = 1/Q
 *   dsp_svf_tick       one SVF step: bandpass and lowpass outputs
 *   dsp_svf_tick_gk    one SVF step from g and k directly (modulated cutoff)
 *   dsp_biquad_design  RBJ biquad from prewarped cos(w0), alpha and A
 *   dsp_biquad_make    RBJ biquad from frequency, Q and gain
 *   dsp_biquad_tick    one biquad step, transposed direct form II
 *   dsp_eq3_make/tick  low shelf + bell + high shelf
 *   dsp_lr4_make       Linkwitz-Riley 4th-order crossover coefficients
 *   dsp_lr4_split      one crossover step: low and high bands
 */
#ifndef BEKKR_DSP_FILTER_H
#define BEKKR_DSP_FILTER_H

#include "internal.h"

/* ── State-variable filter ────────────────────────────────────────────
 *
 * Linear trapezoidal (topology-preserving transform, zero-delay
 * feedback) SVF: V. Zavalishin, "The Art of VA Filter Design", 2012;
 * also A. Simper, "Solving the continuous SVF equations using
 * trapezoidal integration and equivalent currents", 2013.
 *
 * g = tan(pi·fc/sr), k = 1/Q. A step yields bandpass v1 and lowpass v2;
 * highpass is in − k·v1 − v2, notch in − k·v1, Q-normalised bandpass
 * k·v1. Coefficients: double[DSP_SVF_NCOEF]; state: double[2]. */

enum { DSP_SVF_K = 0, DSP_SVF_A1, DSP_SVF_A2, DSP_SVF_A3, DSP_SVF_NCOEF };

/* tan(pi·hz/sr) with `hz` limited to `max_frac` of the sample rate, so
 * frequencies voiced for 44.1 kHz stay below Nyquist at low rates. */
static inline double dsp_svf_g(double hz, double sample_rate, double max_frac) {
    double lim = max_frac * sample_rate;
    if (hz > lim) hz = lim;
    return tan(BK_PI * hz / sample_rate);
}

/* Coefficients from the prewarped frequency `g` and damping `k` = 1/Q. */
static inline void dsp_svf_make(double c[DSP_SVF_NCOEF], double g, double k) {
    c[DSP_SVF_K] = k;
    c[DSP_SVF_A1] = 1.0 / (1.0 + g * (g + k));
    c[DSP_SVF_A2] = g * c[DSP_SVF_A1];
    c[DSP_SVF_A3] = g * c[DSP_SVF_A2];
}

/* Advance one sample; returns bandpass (v1) and lowpass (v2). */
static inline void dsp_svf_tick(const double c[DSP_SVF_NCOEF], double s[2], double in,
                                double *v1_out, double *v2_out) {
    double v3 = in - s[1];
    double v1 = c[DSP_SVF_A1] * s[0] + c[DSP_SVF_A2] * v3;
    double v2 = s[1] + c[DSP_SVF_A2] * s[0] + c[DSP_SVF_A3] * v3;
    s[0] = 2.0 * v1 - s[0];
    s[1] = 2.0 * v2 - s[1];
    *v1_out = v1;
    *v2_out = v2;
}

/* Same step, computing the coefficients from `g` and `k` on the fly (for
 * per-sample cutoff sweeps). */
static inline void dsp_svf_tick_gk(double s[2], double in, double g, double k,
                                   double *v1_out, double *v2_out) {
    double c[DSP_SVF_NCOEF];
    dsp_svf_make(c, g, k);
    dsp_svf_tick(c, s, in, v1_out, v2_out);
}

/* ── RBJ cookbook biquads ────────────────────────────────────────────
 *
 * R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 * coefficients". Normalised (a0 = 1), run in transposed direct form II.
 * Coefficients: double[DSP_BQ_NCOEF] = b0, b1, b2, a1, a2. State:
 * double[2]. */

typedef enum dsp_biquad_kind {
    DSP_BQ_LOWPASS = 0,
    DSP_BQ_HIGHPASS,
    DSP_BQ_BANDPASS,     /* constant 0 dB peak gain */
    DSP_BQ_NOTCH,
    DSP_BQ_PEAK,         /* bell, uses gain */
    DSP_BQ_LOW_SHELF,    /* uses gain */
    DSP_BQ_HIGH_SHELF    /* uses gain */
} dsp_biquad_kind;

enum { DSP_BQ_B0 = 0, DSP_BQ_B1, DSP_BQ_B2, DSP_BQ_A1, DSP_BQ_A2, DSP_BQ_NCOEF };

/* Butterworth Q (1/√2): maximally flat 2nd-order low/highpass. */
#define DSP_BUTTERWORTH_Q 0.7071067811865476

/* The cookbook's design step from its intermediate values: cs = cos(w0),
 * alpha = sin(w0)/(2Q), A = 10^(gain_db/40) (ignored by the gainless
 * kinds). Split out so units that sweep only the gain can cache cs and
 * alpha. */
static inline void dsp_biquad_design(double c[DSP_BQ_NCOEF], dsp_biquad_kind kind,
                                     double cs, double alpha, double A) {
    double b0, b1, b2, a0, a1, a2;
    switch (kind) {
    case DSP_BQ_LOWPASS:
        b0 = (1.0 - cs) / 2.0; b1 = 1.0 - cs; b2 = b0;
        a0 = 1.0 + alpha; a1 = -2.0 * cs; a2 = 1.0 - alpha;
        break;
    case DSP_BQ_HIGHPASS:
        b0 = (1.0 + cs) / 2.0; b1 = -(1.0 + cs); b2 = b0;
        a0 = 1.0 + alpha; a1 = -2.0 * cs; a2 = 1.0 - alpha;
        break;
    case DSP_BQ_BANDPASS:
        b0 = alpha; b1 = 0.0; b2 = -alpha;
        a0 = 1.0 + alpha; a1 = -2.0 * cs; a2 = 1.0 - alpha;
        break;
    case DSP_BQ_NOTCH:
        b0 = 1.0; b1 = -2.0 * cs; b2 = 1.0;
        a0 = 1.0 + alpha; a1 = -2.0 * cs; a2 = 1.0 - alpha;
        break;
    case DSP_BQ_PEAK: {
        double aA = alpha * A, aoA = alpha / A;
        b0 = 1.0 + aA;  b1 = -2.0 * cs; b2 = 1.0 - aA;
        a0 = 1.0 + aoA; a1 = -2.0 * cs; a2 = 1.0 - aoA;
        break;
    }
    case DSP_BQ_LOW_SHELF: {
        double beta = 2.0 * sqrt(A) * alpha;
        double Ap = A + 1.0, Am = A - 1.0;
        b0 = A * (Ap - Am * cs + beta);
        b1 = 2.0 * A * (Am - Ap * cs);
        b2 = A * (Ap - Am * cs - beta);
        a0 = Ap + Am * cs + beta;
        a1 = -2.0 * (Am + Ap * cs);
        a2 = Ap + Am * cs - beta;
        break;
    }
    default: { /* DSP_BQ_HIGH_SHELF */
        double beta = 2.0 * sqrt(A) * alpha;
        double Ap = A + 1.0, Am = A - 1.0;
        b0 = A * (Ap + Am * cs + beta);
        b1 = -2.0 * A * (Am + Ap * cs);
        b2 = A * (Ap + Am * cs - beta);
        a0 = Ap - Am * cs + beta;
        a1 = 2.0 * (Am - Ap * cs);
        a2 = Ap - Am * cs - beta;
        break;
    }
    }
    c[DSP_BQ_B0] = b0 / a0; c[DSP_BQ_B1] = b1 / a0; c[DSP_BQ_B2] = b2 / a0;
    c[DSP_BQ_A1] = a1 / a0; c[DSP_BQ_A2] = a2 / a0;
}

/* Design a biquad at `f0` Hz (limited to 0.49·sample_rate; pre-clamp
 * for a stricter guard), quality `q` and, for bell and shelves,
 * `gain_db`. */
static inline void dsp_biquad_make(double c[DSP_BQ_NCOEF], dsp_biquad_kind kind, double f0,
                                   double q, double gain_db, double sample_rate) {
    double lim = 0.49 * sample_rate;
    if (f0 > lim) f0 = lim;
    double omega = BK_TWO_PI * f0 / sample_rate;
    double alpha = sin(omega) / (2.0 * q);
    dsp_biquad_design(c, kind, cos(omega), alpha, pow(10.0, gain_db / 40.0));
}

static inline double dsp_biquad_tick(const double c[DSP_BQ_NCOEF], double s[2], double x) {
    double y = c[DSP_BQ_B0] * x + s[0];
    s[0] = c[DSP_BQ_B1] * x - c[DSP_BQ_A1] * y + s[1];
    s[1] = c[DSP_BQ_B2] * x - c[DSP_BQ_A2] * y;
    return y;
}

/* ── Three-band EQ ────────────────────────────────────────────────────
 *
 * Low shelf at 100 Hz, bell at a swept frequency, high shelf at 8 kHz,
 * all Q 0.7. Coefficients: double[3][DSP_BQ_NCOEF] (low, mid, high);
 * state: double[3][2]. */

static inline void dsp_eq3_make(double c[3][DSP_BQ_NCOEF], double low_db, double mid_db,
                                double high_db, double mid_hz, double sample_rate) {
    dsp_biquad_make(c[0], DSP_BQ_LOW_SHELF, 100.0, 0.7, low_db, sample_rate);
    dsp_biquad_make(c[1], DSP_BQ_PEAK, mid_hz, 0.7, mid_db, sample_rate);
    dsp_biquad_make(c[2], DSP_BQ_HIGH_SHELF, 8000.0, 0.7, high_db, sample_rate);
}

static inline double dsp_eq3_tick(const double c[3][DSP_BQ_NCOEF], double s[3][2], double x) {
    x = dsp_biquad_tick(c[0], s[0], x);
    x = dsp_biquad_tick(c[1], s[1], x);
    return dsp_biquad_tick(c[2], s[2], x);
}

/* ── Linkwitz-Riley crossover ─────────────────────────────────────────
 *
 * 4th order (24 dB/oct): each band is the same Butterworth section run
 * twice, so the bands sum to an allpass (flat magnitude). S. H.
 * Linkwitz, "Active Crossover Networks for Noncoincident Drivers",
 * J. Audio Eng. Soc. 24(1), 1976. Coefficients: double[2][DSP_BQ_NCOEF]
 * (low, high); state per channel: double[4][2]. */

static inline void dsp_lr4_make(double c[2][DSP_BQ_NCOEF], double fc, double sample_rate) {
    dsp_biquad_make(c[0], DSP_BQ_LOWPASS, fc, DSP_BUTTERWORTH_Q, 0.0, sample_rate);
    dsp_biquad_make(c[1], DSP_BQ_HIGHPASS, fc, DSP_BUTTERWORTH_Q, 0.0, sample_rate);
}

static inline void dsp_lr4_split(const double c[2][DSP_BQ_NCOEF], double s[4][2], double x,
                                 double *lo, double *hi) {
    *lo = dsp_biquad_tick(c[0], s[1], dsp_biquad_tick(c[0], s[0], x));
    *hi = dsp_biquad_tick(c[1], s[3], dsp_biquad_tick(c[1], s[2], x));
}

#endif /* BEKKR_DSP_FILTER_H */
