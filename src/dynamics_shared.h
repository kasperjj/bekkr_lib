/*
 * Private helpers shared by the dynamics batch (compressors, gates,
 * tempo-locked gain units). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_DYNAMICS_SHARED_H
#define BEKKR_DYNAMICS_SHARED_H

#include "internal.h"

/* Soft-knee static curve (quadratic spline through the knee), as in
 * Giannoulis, Massberg & Reiss 2012. Returns gain reduction in dB (>= 0)
 * for a detector level `env_db`. */
static inline double bk_dyn_knee_gr_db(double env_db, double thr_db, double ratio,
                                       double knee) {
    double over = env_db - thr_db;
    double y_db;
    if (2.0 * over < -knee) {
        y_db = env_db;
    } else if (2.0 * over > knee) {
        y_db = thr_db + over / ratio;
    } else {
        double term = over + knee / 2.0;
        y_db = env_db + (1.0 / ratio - 1.0) * term * term / (2.0 * knee);
    }
    double gr_db = env_db - y_db;
    return gr_db < 0.0 ? 0.0 : gr_db;
}

/* The bus compressors' single "speed" control: attack and release move
 * together along a squared profile, slow (30.5 ms / 1550 ms) at 0 to
 * fast (0.5 ms / 50 ms) at 1. Writes one-pole coefficients. */
static inline void bk_dyn_speed_coeffs(double speed, double sample_rate,
                                       double *atk, double *rel) {
    double slow = (1.0 - speed) * (1.0 - speed);
    double atk_ms = 0.5 + slow * 30.0;
    double rel_ms = 50.0 + slow * 1500.0;
    *atk = bk_onepole_tau(atk_ms * 0.001, sample_rate);
    *rel = bk_onepole_tau(rel_ms * 0.001, sample_rate);
}

/* Beat divisions shared by the tempo-locked units. Index → length in
 * beats (quarter notes). */
#define BK_DYN_NUM_DIVISIONS 10
#define BK_DYN_DIVISION_LABELS \
    { "1/1", "1/2.", "1/2", "1/4.", "1/4T", "1/4", "1/8.", "1/8T", "1/8", "1/16" }

static inline double bk_dyn_division_beats(int index) {
    /* In twelfths of a beat, so triplets stay exact. */
    static const double twelfths[BK_DYN_NUM_DIVISIONS] = {
        48.0, 36.0, 24.0, 18.0, 16.0, 12.0, 9.0, 8.0, 6.0, 3.0
    };
    if (index < 0) index = 0;
    if (index >= BK_DYN_NUM_DIVISIONS) index = BK_DYN_NUM_DIVISIONS - 1;
    return twelfths[index] / 12.0;
}

#endif /* BEKKR_DYNAMICS_SHARED_H */
