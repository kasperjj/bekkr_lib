/*
 * bk_multitap_delay — three-tap stereo delay.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Three echoes, each with its own time, pan position and one-knob
 * lowpass/highpass tone, so every echo can sit at a different distance
 * and brightness and the pattern builds depth across the stereo field.
 * Feedback makes the whole pattern repeat, darkening slightly on each
 * pass like a hardware delay. Tap-time changes glide tape-style instead
 * of clicking, so they are playable and worth modulating. Stereo in
 * (summed to mono into the delay line), stereo out.
 *
 * Topology: one mono delay line, three linearly interpolated taps. Each
 * tap goes through its own state-variable LP/HP filter, then is
 * equal-power panned; the three are summed at 1/√3. The mean of the
 * filtered taps, scaled by feedback and smoothed by a fixed 10 kHz
 * one-pole, is written back with the input.
 *
 * Tempo sync is up to the host: tap times are in seconds, e.g.
 * bk_beats_to_seconds(1.0f / 3.0f, bpm) for an eighth-note triplet.
 * The defaults are 1/8T, 1/4 and 1/2 at 120 BPM.
 *
 * Memory: the delay line lives in memory you provide. Its size sets the
 * longest tap time; bk_multitap_delay_memory_size() tells you how much
 * to allocate for a given maximum. Times beyond what fits are clamped.
 *
 * References:
 *   V. Zavalishin, "The Art of VA Filter Design", 2012 (the
 *   topology-preserving state-variable filter on each tap).
 *
 * Example:
 *   size_t size = bk_multitap_delay_memory_size(48000.0f, 2.0f);
 *   bk_multitap_delay d;
 *   bk_multitap_delay_init(&d, 48000.0f, malloc(size), size);
 *   bk_multitap_delay_set_param(&d, BK_MULTITAP_DELAY_TIME1,
 *                               bk_beats_to_seconds(0.75f, 128.0f));
 *   bk_multitap_delay_process(&d, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_MULTITAP_DELAY_H
#define BEKKR_MULTITAP_DELAY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_multitap_delay_param {
    BK_MULTITAP_DELAY_TIME1 = 0,  /* s, 0.001 .. 5, default 1/6 (1/8T @ 120) */
    BK_MULTITAP_DELAY_PAN1,       /* -1 (left) .. 1 (right), default -0.5 */
    BK_MULTITAP_DELAY_FILTER1,    /* -1 (LP) .. 0 (off) .. 1 (HP), default 0 */
    BK_MULTITAP_DELAY_TIME2,      /* s, default 0.5 (1/4 @ 120) */
    BK_MULTITAP_DELAY_PAN2,       /* default 0.5 */
    BK_MULTITAP_DELAY_FILTER2,    /* default -0.3 */
    BK_MULTITAP_DELAY_TIME3,      /* s, default 1 (1/2 @ 120) */
    BK_MULTITAP_DELAY_PAN3,       /* default 0 */
    BK_MULTITAP_DELAY_FILTER3,    /* default -0.6 */
    BK_MULTITAP_DELAY_FEEDBACK,   /* 0 .. 1, default 0.35 */
    BK_MULTITAP_DELAY_MIX,        /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_MULTITAP_DELAY_NUM_PARAMS
} bk_multitap_delay_param;

/* Maximum tap time the generic interface allocates for. */
#define BK_MULTITAP_DELAY_GENERIC_MAX_TIME 5.0f

typedef struct bk_multitap_delay_tap {
    double target_len;   /* samples */
    double cur_len;      /* gliding delay, samples; 0 = not started */
    int    filter_on;
    int    is_lowpass;
    double svf[4];          /* SVF coefficients */
    double svf_s[2];        /* SVF state */
    double gain_l, gain_r;  /* equal-power pan */
} bk_multitap_delay_tap;

typedef struct bk_multitap_delay {
    float  params[BK_MULTITAP_DELAY_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double feedback;
    double glide_coef;
    double fb_lp_coef;
    bk_multitap_delay_tap taps[3];
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double fb_lp;
} bk_multitap_delay;

/* Bytes needed for tap times of up to `max_time` seconds. */
size_t bk_multitap_delay_memory_size(float sample_rate, float max_time);

/* `memory` must stay valid for the delay's lifetime and be at least
 * bk_multitap_delay_memory_size(sample_rate, 0.001f) bytes. */
bk_status bk_multitap_delay_init(bk_multitap_delay *d, float sample_rate, void *memory,
                                 size_t memory_size);
void  bk_multitap_delay_reset(bk_multitap_delay *d);
void  bk_multitap_delay_set_param(bk_multitap_delay *d, int param, float value);
float bk_multitap_delay_get_param(const bk_multitap_delay *d, int param);
/* Longest tap time the provided memory allows, in seconds. */
float bk_multitap_delay_max_time(const bk_multitap_delay *d);
/* One stereo frame, in place. */
void  bk_multitap_delay_tick(bk_multitap_delay *d, float *l, float *r);
void  bk_multitap_delay_process(bk_multitap_delay *d, const float *in_l, const float *in_r,
                                float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_multitap_delay_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MULTITAP_DELAY_H */
