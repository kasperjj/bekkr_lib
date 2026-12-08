/*
 * Private helpers shared by the voice units (supersaw, sub_osc,
 * pulse_osc, phase_distortion, fm_voice, additive, formant_osc, noise,
 * plucked_string, bowed_string, blown_pipe). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_VOICES_SHARED_H
#define BEKKR_VOICES_SHARED_H

#include "internal.h"

/* ── Pitch helpers ────────────────────────────────────────────────── */

/* Semitones → frequency multiplier. Exactly 1 at 0. */
static inline double bkv_semitones(double st) {
    return (st == 0.0) ? 1.0 : pow(2.0, st / 12.0);
}

/* Portamento: one-pole glide of `freq` toward `target`. `coef` == 0
 * means "no glide": snap exactly. */
static inline double bkv_glide(double freq, double target, double coef) {
    if (coef <= 0.0) return target;
    return freq + (target - freq) * coef;
}

/* Glide time constant (s) → per-sample coefficient; 0 → no glide. */
static inline double bkv_glide_coef(double tau, double sample_rate) {
    return (tau <= 0.0) ? 0.0 : bk_onepole_tau(tau, sample_rate);
}

/* ── Noise ────────────────────────────────────────────────────────── */

/* Per-instance xorshift32 PRNG. Returns 31 bits (like rand()). */
static inline int bkv_rand(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (int)(x >> 1);
}

#define BKV_SEED 0x2545F491u

/* White noise on a 2001-step grid in [-1, 1] (the original's
 * `(rand() % 2001 - 1000) / 1000`). */
static inline double bkv_white(uint32_t *s) {
    return (double)((bkv_rand(s) % 2001) - 1000) / 1000.0;
}

/* ── Single delay-loop string/tube ────────────────────────────────────
 *
 * One circular delay line of `period` samples closed by a one-pole
 * lowpass (damping), a loop gain and a first-order allpass for the
 * fractional part of the period (after Jaffe & Smith). Shared by
 * plucked_string, bowed_string and blown_pipe. */

/* Longest loop at 44.1 kHz, in samples (lowest note ≈ 10.8 Hz). */
#define BKV_LOOP_LEN_REF 4096
/* Shortest loop in samples, at any rate. */
#define BKV_LOOP_MIN 4

/* The delay loop shared by the string and pipe models. Private. */
#ifndef BK_STRING_LOOP_DEFINED
#define BK_STRING_LOOP_DEFINED
typedef struct bk_string_loop {
    float *buf;
    int    cap;      /* buffer length */
    int    pos;      /* read/write head */
    int    period;   /* integer loop length; 0 = silent */
    double frac;     /* fractional part realised by the allpass, 0 .. 1.5 */
    double lp;       /* damping lowpass state */
    double ap_x, ap_y;
} bk_string_loop;
#endif

static inline size_t bkv_loop_bytes(double sample_rate) {
    return (size_t)bk_scale_len(BKV_LOOP_LEN_REF, sample_rate) * sizeof(float);
}

/* Split an ideal (fractional) period into integer + allpass parts. The
 * integer part is ideal − 0.5 truncated, so frac stays in 0.5 .. 1.5,
 * keeping the allpass pole away from −1. */
static inline void bkv_loop_split(const bk_string_loop *l, double ideal, int *period, double *frac) {
    int p = (int)(ideal - 0.5);
    if (p < BKV_LOOP_MIN) p = BKV_LOOP_MIN;
    if (p > l->cap) p = l->cap;
    double f = ideal - (double)p;
    if (f < 0.0) f = 0.0;
    if (f > 1.5) f = 1.5;
    *period = p;
    *frac = f;
}

static inline void bkv_loop_clear_filters(bk_string_loop *l) {
    l->lp = 0.0;
    l->ap_x = 0.0;
    l->ap_y = 0.0;
}

/* Damping lowpass + loop gain + tuning allpass on the sample `curr`
 * just read at the head. Returns the value to write back. */
static inline double bkv_loop_filter(bk_string_loop *l, double curr, double damp_coef, double gain) {
    l->lp += damp_coef * (curr - l->lp);
    double ap_in = l->lp * gain;
    double c = (1.0 - l->frac) / (1.0 + l->frac);
    double out = c * (ap_in - l->ap_y) + l->ap_x;
    l->ap_x = ap_in;
    l->ap_y = out;
    return out;
}

static inline void bkv_loop_write_advance(bk_string_loop *l, double v) {
    l->buf[l->pos] = (float)v;
    l->pos = (l->pos + 1) % l->period;
}

/* Damping 0..1 → one-pole coefficient (0.95 bright .. 0.10 dull at
 * 44.1 kHz), rescaled so the cutoff holds at `sample_rate`. */
static inline double bkv_damp_coef(double damping, double sample_rate) {
    return bk_onepole_rescale(0.95 - damping * 0.85, sample_rate);
}

/* ── Output limiter ───────────────────────────────────────────────────
 *
 * The original engine ran every voice into a brick-wall limiter on its
 * master output; the bowed and blown models leaned on it, building up
 * well past ±1 on held notes. This is a mono port of that limiter
 * (threshold 0.99, ~0.5 ms attack, ~150 ms release, snap-down on gross
 * overs, final hard clip) so those units stay within ±1 on their own.
 * Below the threshold it is transparent. */

#define BKV_LIMIT_ATK_REF 0.0442     /* per-sample coefficients at 44.1 kHz */
#define BKV_LIMIT_REL_REF 0.000151

/* One sample through the limiter. `gain` is its state (start at 1);
 * `atk`/`rel` are BKV_LIMIT_*_REF rescaled to the sample rate. */
static inline double bkv_limit(double x, double *gain, double atk, double rel) {
    const double thresh = 0.99;
    double peak = fabs(x);
    double target = (peak > thresh) ? (thresh / peak) : 1.0;
    if (peak * *gain > 1.5) {
        *gain = target;
    } else {
        double c = (target < *gain) ? atk : rel;
        *gain += c * (target - *gain);
    }
    x *= *gain;
    if (x > 1.0) x = 1.0;
    if (x < -1.0) x = -1.0;
    return x;
}

#endif /* BEKKR_VOICES_SHARED_H */
