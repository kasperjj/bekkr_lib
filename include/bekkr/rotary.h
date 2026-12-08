/*
 * bk_rotary — rotary speaker effect.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Pitch wobble and volume tremolo locked together like a spinning horn.
 * Speed sweeps from a slow chorale swirl (0.3 Hz) to a fast tremolo
 * shimmer (8 Hz). The classic move is to modulate speed with an envelope
 * or slow ramp for the spin-up and spin-down between sections. Organ,
 * electric piano, pads: anything sustained learns to spin. Mono in, mono
 * out.
 *
 * Topology: a 15 ms delay tap swung ±5 ms by a sine LFO (Doppler pitch
 * shift), multiplied by the same LFO a quarter cycle later as amplitude
 * modulation (±40 % at full depth), blended with the dry signal.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_rotary_memory_size() for the size at your sample rate (8 KB at
 * 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_rotary_memory_size(48000.0f);
 *   bk_rotary r;
 *   bk_rotary_init(&r, 48000.0f, malloc(size), size);
 *   bk_rotary_set_param(&r, BK_ROTARY_SPEED, 6.5f);   // fast
 *   bk_rotary_process(&r, buf, buf, n);
 */
#ifndef BEKKR_ROTARY_H
#define BEKKR_ROTARY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_rotary_param {
    BK_ROTARY_SPEED = 0,  /* Hz, 0.3 .. 8, default 0.8034 */
    BK_ROTARY_DEPTH,      /* 0 .. 1, default 0.6 */
    BK_ROTARY_MIX,        /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_ROTARY_NUM_PARAMS
} bk_rotary_param;

typedef struct bk_rotary {
    float  params[BK_ROTARY_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double phase_inc;
    double base_len, swing_len;   /* samples */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double phase;
} bk_rotary;

size_t bk_rotary_memory_size(float sample_rate);
bk_status bk_rotary_init(bk_rotary *r, float sample_rate, void *memory, size_t memory_size);
void  bk_rotary_reset(bk_rotary *r);
void  bk_rotary_set_param(bk_rotary *r, int param, float value);
float bk_rotary_get_param(const bk_rotary *r, int param);
float bk_rotary_tick(bk_rotary *r, float in);
void  bk_rotary_process(bk_rotary *r, const float *in, float *out, int frames);

extern const bk_unit_class bk_rotary_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ROTARY_H */
