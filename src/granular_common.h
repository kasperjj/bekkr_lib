/*
 * Private helpers shared by the granular units (granular, granular_blur,
 * granular_freeze). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   bk_grains_sum   window, read and advance every active grain
 */
#ifndef BEKKR_GRANULAR_COMMON_H
#define BEKKR_GRANULAR_COMMON_H

#include "internal.h"
#include "bekkr/granular.h"

/* Sum every active grain through a Hann window, reading the ring buffer
 * with a Hermite interpolator (grains read at shifted pitch, where
 * linear interpolation grits the top end), then advance each grain.
 * Sets *any_active (if non-NULL) when at least one grain sounded. */
static inline double bk_grains_sum(bk_granular_grain *g, int num, const float *buf,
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

#endif /* BEKKR_GRANULAR_COMMON_H */
