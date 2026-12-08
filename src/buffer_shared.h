/*
 * Private helpers shared by the buffer-based units (granular family,
 * reverse, stutter, tape loop, tape echo, tape). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_BUFFER_SHARED_H
#define BEKKR_BUFFER_SHARED_H

#include "internal.h"
#include "bekkr/granular.h"

/* ── Per-instance random numbers ──────────────────────────────────────
 *
 * Park–Miller "minimal standard" generator (multiplier 16807, modulus
 * 2^31 − 1, Schrage's factorization), the algorithm behind the C library
 * rand() of the platform these units were voiced on. A state seeded with
 * 1 reproduces an unseeded rand() sequence there. Returns
 * 0 .. BK_BUF_RAND_MAX.
 *
 *   S. K. Park and K. W. Miller, "Random number generators: good ones
 *   are hard to find", Communications of the ACM 31(10), 1988. */
#define BK_BUF_RAND_MAX 2147483647

static inline uint32_t bk_buf_rand_seed(uint32_t seed) {
    return seed % 0x7fffffffu;
}

static inline int32_t bk_buf_rand(uint32_t *state) {
    int32_t x = (int32_t)*state;
    if (x == 0) x = 123459876;
    int32_t hi = x / 127773, lo = x % 127773;
    int32_t t = 16807 * lo - 2836 * hi;
    if (t < 0) t += 0x7fffffff;
    *state = (uint32_t)t;
    return t;
}

/* ── Grains ───────────────────────────────────────────────────────── */

/* Sum every active grain through a Hann window, reading the ring buffer
 * with a Hermite interpolator (grains read at shifted pitch, where
 * linear interpolation grits the top end), then advance each grain.
 * Used by granular, granular_blur and granular_freeze. Sets *any_active
 * when at least one grain sounded. */
static inline double bk_buf_grains_sum(bk_granular_grain *g, int num, const float *buf,
                                       int len, int *any_active) {
    double wet = 0.0;
    int any = 0;
    for (int i = 0; i < num; i++) {
        if (!g[i].active) continue;
        any = 1;
        double env = 0.5 - 0.5 * cos(BK_TWO_PI * g[i].phase);
        double pos = g[i].pos;
        while (pos < 0.0) pos += (double)len;
        while (pos >= (double)len) pos -= (double)len;
        double s = bk_ring_hermite(buf, len, pos);
        wet += s * env * g[i].amp;

        g[i].pos += g[i].pitch;
        while (g[i].pos >= len) g[i].pos -= len;
        while (g[i].pos < 0) g[i].pos += len;
        g[i].phase += 1.0 / (double)g[i].length;
        if (g[i].phase >= 1.0) g[i].active = 0;
    }
    if (any_active) *any_active = any;
    return wet;
}

/* Linear read from a ring buffer at `pos` (0 <= pos < len). */
static inline double bk_buf_read_linear(const float *buf, int len, double pos) {
    int i0 = (int)pos;
    int i1 = (i0 + 1) % len;
    double frac = pos - (double)i0;
    return (double)buf[i0] * (1.0 - frac) + (double)buf[i1] * frac;
}

#endif /* BEKKR_BUFFER_SHARED_H */
