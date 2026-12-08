/*
 * bk_plate — stereo plate reverb.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic studio plate: instant dense bloom, bright sheen, more
 * splash than space. Flatters drums and percussive material; the fast
 * build-up keeps rhythmic playing articulate where a hall would blur it.
 * Stereo in (summed to mono into the tank), stereo out.
 *
 * Topology: input bandwidth lowpass → four series input diffusers → a
 * "figure-eight" tank of two cross-coupled loops, each with a modulated
 * allpass, delay, damping lowpass, decay gain, fixed allpass and second
 * delay. Each output channel sums seven taps spread across both loops,
 * following the paper's output table.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_plate_memory_size() for the size at your sample rate (about 130 KB
 * at 44.1 kHz). Delay lengths scale with sample rate so the voicing holds.
 *
 * References:
 *   J. Dattorro, "Effect Design, Part 1: Reverberator and Other
 *   Filters", J. Audio Eng. Soc. 45(9), 1997.
 *
 * Example:
 *   size_t size = bk_plate_memory_size(48000.0f);
 *   bk_plate p;
 *   bk_plate_init(&p, 48000.0f, malloc(size), size);
 *   bk_plate_process(&p, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_PLATE_H
#define BEKKR_PLATE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_plate_param {
    BK_PLATE_DECAY = 0,  /* 0 .. 1, default 0.7: tail length */
    BK_PLATE_DAMPING,    /* 0 .. 1, default 0.35: HF loss as the tail decays */
    BK_PLATE_BANDWIDTH,  /* 0 .. 1, default 0.7: brightness entering the plate */
    BK_PLATE_MIX,        /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_PLATE_NUM_PARAMS
} bk_plate_param;

/* A circular delay line inside the plate. Private. */
typedef struct bk_plate_line {
    float *buf;
    int    len;
    int    pos;
} bk_plate_line;

typedef struct bk_plate {
    float  params[BK_PLATE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double decay, damp_coef, bw_coef;
    double mod_base1, mod_base2;  /* modulated allpass delays, samples */
    double lfo_depth;             /* samples */
    double lfo_inc;
    int    taps_l[7], taps_r[7];  /* output tap offsets, samples */
    /* lines */
    bk_plate_line diff[4];        /* input diffusers */
    bk_plate_line map1, tdl1, ap2, tdl2;   /* loop 1 */
    bk_plate_line map3, tdl3, ap4, tdl4;   /* loop 2 */
    /* state */
    double lp_in, lp_damp1, lp_damp2;
    double fb1, fb2;
    double lfo_phase;
} bk_plate;

size_t bk_plate_memory_size(float sample_rate);
bk_status bk_plate_init(bk_plate *p, float sample_rate, void *memory, size_t memory_size);
void  bk_plate_reset(bk_plate *p);
void  bk_plate_set_param(bk_plate *p, int param, float value);
float bk_plate_get_param(const bk_plate *p, int param);
/* One stereo frame, in place. */
void  bk_plate_tick(bk_plate *p, float *l, float *r);
void  bk_plate_process(bk_plate *p, const float *in_l, const float *in_r,
                       float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_plate_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PLATE_H */
