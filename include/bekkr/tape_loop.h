/*
 * bk_tape_loop — trimmable two-second tape loop.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Continuously records the last two seconds of input (until frozen); a
 * single playhead loops between two trim points in that recording.
 * Bracket the phrase you want with trim in / trim out (0 = oldest,
 * 1 = newest), freeze to keep it, then drift the trims and vary the
 * speed (signed: forward, slow, paused or reversed) for looping,
 * tape-collage and long-feedback-loop style work. Drive adds tape-like
 * compression and gentle even-order saturation to the loop. Pairs
 * naturally with live input. Mono in, mono out.
 *
 * Speed while recording: the trim points sit at fixed distances behind
 * the moving write head, so while recording a speed of 0 plays the
 * input delayed at normal speed and speed s plays at (1 + s)×. While
 * frozen, speed is the playback rate directly (1 = normal, -1 =
 * reversed). Moving trim in moves the loop and the playhead with it.
 *
 * Topology: 2 s ring buffer, linear-interpolated playhead tracked
 * relative to trim in and wrapped symmetrically in both directions;
 * optional biased tanh drive blended in by the drive amount.
 *
 * Reset: like a tape machine's stop, reset keeps the recording while
 * freeze is on and clears it otherwise; the playhead returns to trim in.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_tape_loop_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_tape_loop_memory_size(48000.0f);
 *   bk_tape_loop t;
 *   bk_tape_loop_init(&t, 48000.0f, malloc(size), size);
 *   bk_tape_loop_process(&t, buf, buf, n);           // record
 *   bk_tape_loop_set_param(&t, BK_TAPE_LOOP_FREEZE, 1);
 *   bk_tape_loop_set_param(&t, BK_TAPE_LOOP_TRIM_IN, 0.5f);
 *   bk_tape_loop_set_param(&t, BK_TAPE_LOOP_SPEED, -1.0f);
 */
#ifndef BEKKR_TAPE_LOOP_H
#define BEKKR_TAPE_LOOP_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_tape_loop_param {
    BK_TAPE_LOOP_SPEED = 0,  /* -2 .. 2, default 1: playhead rate (see above) */
    BK_TAPE_LOOP_TRIM_IN,    /* 0 .. 1, default 0: loop start, oldest .. newest */
    BK_TAPE_LOOP_TRIM_OUT,   /* 0 .. 1, default 1: loop end */
    BK_TAPE_LOOP_FREEZE,     /* bool, default 0: stop recording */
    BK_TAPE_LOOP_DRIVE,      /* 0 .. 1, default 0: tape saturation on the loop */
    BK_TAPE_LOOP_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_TAPE_LOOP_NUM_PARAMS
} bk_tape_loop_param;

typedef struct bk_tape_loop {
    float  params[BK_TAPE_LOOP_NUM_PARAMS];
    double sample_rate;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double play;   /* playhead, samples after trim in */
} bk_tape_loop;

size_t bk_tape_loop_memory_size(float sample_rate);
bk_status bk_tape_loop_init(bk_tape_loop *t, float sample_rate, void *memory, size_t memory_size);
void  bk_tape_loop_reset(bk_tape_loop *t);
void  bk_tape_loop_set_param(bk_tape_loop *t, int param, float value);
float bk_tape_loop_get_param(const bk_tape_loop *t, int param);
float bk_tape_loop_tick(bk_tape_loop *t, float in);
void  bk_tape_loop_process(bk_tape_loop *t, const float *in, float *out, int frames);

extern const bk_unit_class bk_tape_loop_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TAPE_LOOP_H */
