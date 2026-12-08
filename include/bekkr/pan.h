/*
 * bk_pan — place a mono signal in the stereo field.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Mono in, stereo out. `pan` runs from -1 (left) through 0 (centre) to
 * 1 (right); `law` decides how the two gains trade off:
 *
 *   Constant power (default)  θ = (pan + 1) · π/4,
 *                             L = cos θ, R = sin θ.
 *                             L² + R² = 1 everywhere, so a source keeps
 *                             its loudness as it moves; each side is
 *                             -3 dB at the centre.
 *   Balance                   L = min(1, 1 − pan), R = min(1, 1 + pan).
 *                             Unity on both sides at the centre; the far
 *                             side fades linearly to silence. No centre
 *                             dip, but a source gets louder in the
 *                             middle (+3 dB in power).
 *   Linear                    L = (1 − pan) / 2, R = (1 + pan) / 2.
 *                             L + R = 1: mono-compatible sums, -6 dB per
 *                             side at the centre.
 *
 * The gains are computed when the param changes (memoized: setting the
 * same value again is free) and applied exactly, with no smoothing, so
 * the unit follows audio-rate modulation sample for sample. Ramp the
 * param yourself (or modulate it from a smooth source) if you set it in
 * big jumps at block rate.
 *
 * Uses: give each mono voice in a patch its own place (pan → plate or
 * any stereo effect); auto-pan by modulating `pan` from an LFO in a
 * patch (bk_patch_modulate with depth 0.5 sweeps the full range from a
 * bipolar LFO). Stateless.
 *
 * Example:
 *   bk_pan p;
 *   bk_pan_init(&p, 48000.0f);
 *   bk_pan_set_param(&p, BK_PAN_PAN, -0.5f);
 *   bk_pan_process(&p, mono, out_l, out_r, n);
 */
#ifndef BEKKR_PAN_H
#define BEKKR_PAN_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_pan_param {
    BK_PAN_PAN = 0,  /* -1 (left) .. 1 (right), default 0 */
    BK_PAN_LAW,      /* enum bk_pan_law, default constant power */
    BK_PAN_NUM_PARAMS
} bk_pan_param;

typedef enum bk_pan_law {
    BK_PAN_CONSTANT_POWER = 0,
    BK_PAN_BALANCE,
    BK_PAN_LINEAR
} bk_pan_law;

typedef struct bk_pan {
    float  params[BK_PAN_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double gain_l, gain_r;
} bk_pan;

bk_status bk_pan_init(bk_pan *p, float sample_rate);
void  bk_pan_reset(bk_pan *p);
void  bk_pan_set_param(bk_pan *p, int param, float value);
float bk_pan_get_param(const bk_pan *p, int param);
/* Current left/right gains (what the next sample is multiplied by). */
void  bk_pan_gains(const bk_pan *p, float *gain_l, float *gain_r);
void  bk_pan_tick(bk_pan *p, float in, float *out_l, float *out_r);
/* `in` may be the same buffer as `out_l` or `out_r`. */
void  bk_pan_process(bk_pan *p, const float *in, float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_pan_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PAN_H */
