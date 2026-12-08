/*
 * bk_delay — feedback delay with darkening, saturating repeats.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A delay with character: each repeat passes through a lowpass (tone)
 * and a soft tanh saturator, so the echoes darken and pick up grit at
 * high feedback instead of building into harsh digital runaway. Time
 * changes glide tape-style (~50 ms) rather than clicking, so time is
 * playable and worth modulating. Mono in, mono out.
 *
 * Memory: the delay line lives in memory you provide. Its size sets the
 * longest possible delay; bk_delay_memory_size() tells you how much to
 * allocate for a given maximum. Times beyond what fits are clamped.
 *
 * Tempo sync is up to the host: bk_beats_to_seconds(0.5f, bpm) gives an
 * eighth note.
 *
 * Example:
 *   size_t size = bk_delay_memory_size(48000.0f, 2.0f);
 *   void *mem = malloc(size);
 *   bk_delay d;
 *   bk_delay_init(&d, 48000.0f, mem, size);
 *   bk_delay_set_param(&d, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, 120.0f));
 *   bk_delay_process(&d, buf, buf, n);
 */
#ifndef BEKKR_DELAY_H
#define BEKKR_DELAY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_delay_param {
    BK_DELAY_TIME = 0,   /* s, 0.001 .. 4, default 0.25 */
    BK_DELAY_FEEDBACK,   /* 0 .. 1, default 0.4 */
    BK_DELAY_TONE,       /* Hz, 300 .. 20000, default 6500 */
    BK_DELAY_MIX,        /* 0 .. 1 (dry .. wet), default 0.4 */
    BK_DELAY_NUM_PARAMS
} bk_delay_param;

/* Maximum delay the generic interface (bk_delay_class) allocates for. */
#define BK_DELAY_GENERIC_MAX_TIME 4.0f

typedef struct bk_delay {
    float  params[BK_DELAY_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double target_len;   /* samples */
    double feedback;
    double tone_coef;
    double time_coef;    /* delay-time glide */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double cur_len;      /* gliding delay time, samples; 0 = not started */
    double lp;
} bk_delay;

/* Bytes needed for a delay line of up to `max_time` seconds. */
size_t bk_delay_memory_size(float sample_rate, float max_time);

/* `memory` must stay valid for the delay's lifetime and be at least
 * bk_delay_memory_size(sample_rate, 0.001f) bytes. */
bk_status bk_delay_init(bk_delay *d, float sample_rate, void *memory, size_t memory_size);
void  bk_delay_reset(bk_delay *d);
void  bk_delay_set_param(bk_delay *d, int param, float value);
float bk_delay_get_param(const bk_delay *d, int param);
/* Longest delay the provided memory allows, in seconds. */
float bk_delay_max_time(const bk_delay *d);
float bk_delay_tick(bk_delay *d, float in);
void  bk_delay_process(bk_delay *d, const float *in, float *out, int frames);

extern const bk_unit_class bk_delay_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_DELAY_H */
