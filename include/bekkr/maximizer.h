/*
 * bk_maximizer — brick-wall lookahead limiter with a loudness meter.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The last thing on the master bus. Drive lifts the input into the
 * limiter, so perceived loudness goes up while peaks stay under the
 * ceiling. The lookahead lets the gain ease down before a transient
 * arrives instead of slamming it, and an inter-sample peak estimate
 * keeps the ceiling honest after D/A conversion. Release sets how
 * quickly the level comes back. A built-in K-weighted short-term
 * loudness meter (LUFS) tells you how loud the result is: dial drive
 * until it reads your target (around -14 for streaming). Stereo in,
 * stereo out.
 *
 * Topology: drive gain → per-sample required gain (ceiling over the
 * larger of the channel peaks and a 4-point midpoint estimate of the
 * inter-sample peak) pushed into a 5.8 ms lookahead window alongside
 * the delayed audio; the applied gain falls exponentially toward the
 * window minimum (fast enough to land within the window) and recovers
 * with the release one-pole; a final hard clip at the ceiling catches
 * rounding. The loudness meter is a BS.1770 K-weighting filter feeding
 * a 3 s exponential mean-square average (a cheap stand-in for the 3 s
 * sliding window); it does not affect the audio.
 *
 * Latency: bk_maximizer_get_latency() samples (256 at 44.1 kHz).
 *
 * Memory: the lookahead lines live in memory you provide; ask
 * bk_maximizer_memory_size() (about 3 KB at 44.1 kHz).
 *
 * References:
 *   ITU-R Recommendation BS.1770-4, "Algorithms to measure audio
 *   programme loudness and true-peak audio level", 2015.
 *
 * Example:
 *   size_t size = bk_maximizer_memory_size(48000.0f);
 *   bk_maximizer m;
 *   bk_maximizer_init(&m, 48000.0f, malloc(size), size);
 *   bk_maximizer_set_param(&m, BK_MAXIMIZER_DRIVE, 6.0f);
 *   bk_maximizer_process(&m, in_l, in_r, out_l, out_r, n);
 *   float lufs = bk_maximizer_get_loudness(&m);
 */
#ifndef BEKKR_MAXIMIZER_H
#define BEKKR_MAXIMIZER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_maximizer_param {
    BK_MAXIMIZER_DRIVE = 0,  /* dB, 0 .. 18, default 0 */
    BK_MAXIMIZER_CEILING,    /* dB, -3 .. 0, default -1.5 */
    BK_MAXIMIZER_RELEASE,    /* s, 0.01 .. 0.5, default 0.255 */
    BK_MAXIMIZER_NUM_PARAMS
} bk_maximizer_param;

/* Biquad state x1, x2, y1, y2. Private. */
typedef struct bk_maximizer_biquad {
    double x1, x2, y1, y2;
} bk_maximizer_biquad;

typedef struct bk_maximizer {
    float  params[BK_MAXIMIZER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive_lin, ceiling_lin, rel_coef;
    double attack_step;     /* 6 / lookahead */
    double lufs_coef;
    double pre_b[3], pre_a[2], rlb_a[2];   /* K-weighting at this rate */
    /* lookahead lines (host memory) */
    float *buf_l, *buf_r, *gain_targets;
    int    lookahead;
    int    pos;
    /* runtime state */
    double current_gain;
    double tp_x[2][3];
    bk_maximizer_biquad kw_pre[2], kw_rlb[2];
    double lufs_ms;
} bk_maximizer;

size_t bk_maximizer_memory_size(float sample_rate);
bk_status bk_maximizer_init(bk_maximizer *m, float sample_rate, void *memory,
                            size_t memory_size);
void  bk_maximizer_reset(bk_maximizer *m);
void  bk_maximizer_set_param(bk_maximizer *m, int param, float value);
float bk_maximizer_get_param(const bk_maximizer *m, int param);
/* Short-term loudness of the driven signal (before limiting), LUFS. */
float bk_maximizer_get_loudness(const bk_maximizer *m);
/* Gain reduction applied to the most recent output sample, dB (>= 0). */
float bk_maximizer_get_gain_reduction_db(const bk_maximizer *m);
/* Output delay in samples caused by the lookahead. */
int   bk_maximizer_get_latency(const bk_maximizer *m);
void  bk_maximizer_tick(bk_maximizer *m, float *l, float *r);
void  bk_maximizer_process(bk_maximizer *m, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_maximizer_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MAXIMIZER_H */
