/*
 * Private helpers for the dynamics units (compressors, dynamic EQ) and
 * the bus processors with a built-in compressor. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   bk_dyn_knee_gr_db     soft-knee static curve → gain reduction in dB
 *   bk_dyn_speed_coeffs   one "speed" control → attack/release coefficients
 */
#ifndef BEKKR_DYNAMICS_COMMON_H
#define BEKKR_DYNAMICS_COMMON_H

#include "internal.h"

/* Soft-knee static curve (quadratic spline through the knee), as in
 * D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range
 * Compressor Design—A Tutorial and Analysis", JAES 60(6), 2012. Returns
 * gain reduction in dB (>= 0) for a detector level `env_db`. */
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

#endif /* BEKKR_DYNAMICS_COMMON_H */
