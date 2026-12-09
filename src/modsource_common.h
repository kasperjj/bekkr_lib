/*
 * Private helpers shared by the modulation sources (lfo, random_lfo,
 * tides, step_sequencer, pitch_sequencer). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   BK_MOD_NUM_SYNC        number of `sync` choices (index 0 = not synced)
 *   BK_MOD_SYNC_LABELS(f)  initializer for the choice labels, first = f
 *   bk_mod_sync_beats      sync index → cycle length in beats (0 = off)
 *   bk_mod_frac            x − floor(x)
 *   bk_mod_clock_*         beat clock + integrated, beat-locking phase
 *   bk_mod_glide_shape     glide curves for the step sequencers
 *
 * Sync model. Every tempo-aware source keeps its own beat clock, which
 * advances at `tempo` and can be jumped to a host transport position
 * (bk_<id>_sync). The cycle phase is always integrated (phase += inc),
 * so changing the rate or the division never makes the output jump.
 * When synced, a gentle phase-locked loop pulls the integrated phase
 * toward the beat grid (frac(beat / cycle)) with a time constant of
 * about one cycle: while nothing changes the phase sits exactly on the
 * grid, and after a division change it bends smoothly back onto it.
 */
#ifndef BEKKR_MODSOURCE_COMMON_H
#define BEKKR_MODSOURCE_COMMON_H

#include "internal.h"

/* Divisions in beats (quarter notes), longest first. Index 0 is the
 * "not synced" choice (free rate, or note-advance for sequencers). */
#define BK_MOD_NUM_SYNC 17
#define BK_MOD_SYNC_LABELS(first)                                       \
    { first, "16 bars", "8 bars", "4 bars", "2 bars", "1/1", "1/2.",   \
      "1/2", "1/4.", "1/4T", "1/4", "1/8.", "1/8T", "1/8", "1/16T",     \
      "1/16", "1/32" }

static inline double bk_mod_sync_beats(int index) {
    static const double beats[BK_MOD_NUM_SYNC] = {
        0.0, 64.0, 32.0, 16.0, 8.0, 4.0, 3.0, 2.0, 1.5, 4.0 / 3.0, 1.0,
        0.75, 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25, 0.125
    };
    if (index <= 0 || index >= BK_MOD_NUM_SYNC) return 0.0;
    return beats[index];
}

static inline double bk_mod_frac(double x) { return x - floor(x); }

/* Wrap a phase difference into [-0.5, 0.5). */
static inline double bk_mod_wrap_half(double d) {
    return d - floor(d + 0.5);
}

/* The clock state is two doubles kept in the unit struct (public
 * headers cannot see this one): `beat`, quarter notes since start or
 * the last sync, and `phase`, the cycle phase 0 .. 1. */

/* Jump to a host beat position; when synced (cycle_beats > 0) the phase
 * snaps onto the grid. NaN and absurd positions are ignored. */
static inline void bk_mod_clock_sync(double *beat, double *phase, double to,
                                     double cycle_beats) {
    if (!(to == to) || fabs(to) > 1e12) return;
    *beat = to;
    if (cycle_beats > 0.0) *phase = bk_mod_frac(to / cycle_beats);
}

/* Advance one sample. `inc` is cycles per sample, `beat_inc` beats per
 * sample, `cycle_beats` > 0 when synced. Returns 1 when the phase
 * wrapped (a new cycle began). */
static inline int bk_mod_clock_tick(double *beat, double *phase, double inc,
                                    double beat_inc, double cycle_beats) {
    double b = *beat + beat_inc;
    /* Keep precision over very long runs: 768 beats is a multiple of
     * every division. */
    if (b > 1e9) b = bk_mod_frac(b / 768.0) * 768.0;
    *beat = b;
    double p = *phase + inc;
    if (cycle_beats > 0.0) {
        /* PLL toward the grid; gain `inc` = one-cycle time constant.
         * |error| <= 0.5 keeps the step positive (>= inc / 2). */
        double err = bk_mod_wrap_half(bk_mod_frac(b / cycle_beats) - p);
        p += inc * err;
    }
    int wrapped = 0;
    if (p >= 1.0) {
        p -= floor(p);
        wrapped = 1;
    }
    *phase = p;
    return wrapped;
}

/* ── Step-sequencer glide ─────────────────────────────────────────── */

enum { BK_MOD_GLIDE_LINEAR = 0, BK_MOD_GLIDE_EXP, BK_MOD_GLIDE_SCURVE };
#define BK_MOD_GLIDE_SHAPE_LABELS { "Linear", "Exponential", "S-curve" }

/* Progress 0 .. 1 → shaped progress 0 .. 1. */
static inline double bk_mod_glide_shape(int shape, double t) {
    if (t >= 1.0) return 1.0;
    if (t <= 0.0) return 0.0;
    switch (shape) {
    case BK_MOD_GLIDE_EXP: {          /* cubic ease-out: fast, then settles */
        double inv = 1.0 - t;
        return 1.0 - inv * inv * inv;
    }
    case BK_MOD_GLIDE_SCURVE:         /* smoothstep */
        return t * t * (3.0 - 2.0 * t);
    default:
        return t;
    }
}

#endif /* BEKKR_MODSOURCE_COMMON_H */
