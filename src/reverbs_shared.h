/*
 * Private delay-line primitives shared by the reverb units (hall, room,
 * spring, cloud, rumble). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_REVERBS_SHARED_H
#define BEKKR_REVERBS_SHARED_H

#include "internal.h"

/* Schroeder allpass whose delay is the full ring length `len`. */
static inline double bk_rv_ap(float *buf, int len, int *pos, double in, double g) {
    double v = (double)buf[*pos];
    double w = in + g * v;
    buf[*pos] = (float)w;
    if (++*pos >= len) *pos = 0;
    return -g * w + v;
}

/* Allpass reading `base + mod` samples behind the write head of a ring
 * of length `len`, linearly interpolated. */
static inline double bk_rv_ap_mod(float *buf, int len, int *pos, double in, double g,
                                  int base, double mod) {
    double tap = (double)*pos - (double)base - mod;
    while (tap < 0.0) tap += (double)len;
    while (tap >= (double)len) tap -= (double)len;
    int i0 = (int)tap;
    int i1 = i0 + 1; if (i1 >= len) i1 = 0;
    double f = tap - (double)i0;
    double v = (1.0 - f) * (double)buf[i0] + f * (double)buf[i1];
    double w = in + g * v;
    buf[*pos] = (float)w;
    if (++*pos >= len) *pos = 0;
    return -g * w + v;
}

/* Linearly interpolated read `delay` samples behind write position `pos`
 * of a ring of length `len` (0 < delay < len). */
static inline double bk_rv_read_lin(const float *buf, int len, int pos, double delay) {
    double r = (double)pos - delay;
    while (r < 0.0) r += (double)len;
    int i0 = (int)r;
    int i1 = i0 + 1; if (i1 >= len) i1 = 0;
    double f = r - (double)i0;
    return (1.0 - f) * (double)buf[i0] + f * (double)buf[i1];
}

#endif /* BEKKR_REVERBS_SHARED_H */
