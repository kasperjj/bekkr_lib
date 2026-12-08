/*
 * bk_spring — stereo spring reverb.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The boing and drip of a spring tank: transients chirp downward as
 * they spread, and the tail rings close and slightly metallic. Surf
 * guitar, dub sends, electric-piano amp character. Chirp sets how deeply
 * transients boing (0 is a plain echo, 1 a full "sproing"); damping runs
 * the ring from bright to warm. Stereo in, stereo out.
 *
 * Topology: two independent springs, one per channel, with different
 * loop lengths for stereo width. Each is a ~100 Hz one-pole highpass
 * (springs pass no deep lows) → a cascade of 80 first-order allpasses
 * (frequency-dependent group delay: the dispersion that makes the
 * chirp) → a ~100 ms delay line whose output is fed back through a
 * damping lowpass and the decay gain.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_spring_memory_size() for the size at your sample rate (about 37 KB
 * at 44.1 kHz). The allpass cascade is voiced at 44.1 kHz; at other
 * rates each stage's coefficient is mapped to the same break frequency
 * (bilinear warping), which keeps the chirp close but not identical.
 *
 * Example:
 *   size_t size = bk_spring_memory_size(48000.0f);
 *   bk_spring s;
 *   bk_spring_init(&s, 48000.0f, malloc(size), size);
 *   bk_spring_set_param(&s, BK_SPRING_CHIRP, 0.8f);
 *   bk_spring_process(&s, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_SPRING_H
#define BEKKR_SPRING_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_spring_param {
    BK_SPRING_DECAY = 0,  /* 0 .. 1, default 0.6: ring length */
    BK_SPRING_DAMPING,    /* 0 .. 1, default 0.35: bright .. warm */
    BK_SPRING_CHIRP,      /* 0 .. 1, default 0.5: dispersion depth */
    BK_SPRING_MIX,        /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_SPRING_NUM_PARAMS
} bk_spring_param;

#define BK_SPRING_STAGES 80

typedef struct bk_spring {
    float  params[BK_SPRING_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double decay, chirp, damp_alpha, hp_alpha;
    /* per channel */
    float *dly[2];
    int    dly_len[2];
    int    dly_pos[2];
    double ap_x[2][BK_SPRING_STAGES];
    double ap_y[2][BK_SPRING_STAGES];
    double damp[2];
    double hp_x[2], hp_y[2];
} bk_spring;

size_t bk_spring_memory_size(float sample_rate);
bk_status bk_spring_init(bk_spring *s, float sample_rate, void *memory, size_t memory_size);
void  bk_spring_reset(bk_spring *s);
void  bk_spring_set_param(bk_spring *s, int param, float value);
float bk_spring_get_param(const bk_spring *s, int param);
/* One stereo frame, in place. */
void  bk_spring_tick(bk_spring *s, float *l, float *r);
void  bk_spring_process(bk_spring *s, const float *in_l, const float *in_r,
                        float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_spring_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SPRING_H */
