/*
 * bk_chorus — stereo chorus.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A stereo thickener: the signal is doubled against slowly detuned
 * copies of itself, two per side moving in opposite directions, with
 * left and right offset for width. Subtle settings read as widening and
 * sheen on a full mix or pad; deeper settings give obvious watery
 * movement. Stereo in, stereo out (each side is chorused on its own).
 *
 * Topology: per channel, one delay line read by two Hermite-interpolated
 * taps whose delays (8 ms base plus up to `depth`) follow a sine LFO
 * half a cycle apart, so one tap is always pitched up while the other is
 * pitched down. The right channel's LFO runs a quarter cycle ahead of
 * the left. The two taps are summed at -3 dB and blended with the dry.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_chorus_memory_size() for the size at your sample rate (16 KB at
 * 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_chorus_memory_size(48000.0f);
 *   bk_chorus c;
 *   bk_chorus_init(&c, 48000.0f, malloc(size), size);
 *   bk_chorus_set_param(&c, BK_CHORUS_DEPTH, 0.004f);
 *   bk_chorus_process(&c, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_CHORUS_H
#define BEKKR_CHORUS_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_chorus_param {
    BK_CHORUS_RATE = 0,  /* Hz, 0.1 .. 5, default 0.3234 */
    BK_CHORUS_DEPTH,     /* s, 0 .. 0.015, default 0.0075: delay swing */
    BK_CHORUS_MIX,       /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_CHORUS_NUM_PARAMS
} bk_chorus_param;

typedef struct bk_chorus {
    float  params[BK_CHORUS_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double phase_inc;
    double base_len;     /* samples */
    double depth_len;    /* samples */
    /* state */
    float *buf_l, *buf_r;
    int    buf_len;
    int    write;
    double phase;        /* 0 .. 1, left channel LFO */
} bk_chorus;

size_t bk_chorus_memory_size(float sample_rate);
bk_status bk_chorus_init(bk_chorus *c, float sample_rate, void *memory, size_t memory_size);
void  bk_chorus_reset(bk_chorus *c);
void  bk_chorus_set_param(bk_chorus *c, int param, float value);
float bk_chorus_get_param(const bk_chorus *c, int param);
/* One stereo frame, in place. */
void  bk_chorus_tick(bk_chorus *c, float *l, float *r);
void  bk_chorus_process(bk_chorus *c, const float *in_l, const float *in_r,
                        float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_chorus_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CHORUS_H */
