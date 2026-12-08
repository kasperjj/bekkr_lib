/*
 * bk_pitch_shift — granular pitch shifter.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Shifts the pitch of incoming audio up or down by up to two octaves
 * without changing its timing. Octaves and fifths for instant
 * harmonies, small shifts for detune, and with feedback the shifted
 * signal is shifted again for spiralling, shimmering ascents (shift
 * +12) or descents (shift -12). Grain length trades smoothness for
 * latency and grit. Mono in, mono out.
 *
 * Topology: input (plus feedback, hard-limited to ±1) is written to a
 * circular buffer. Two read heads travel through it at 2^(shift/12)
 * times normal speed, each under a Hann window half a grain apart, so
 * the windows always sum to one. When a grain ends its head jumps back
 * to shift·grain samples behind the write head, keeping it inside valid
 * audio. Cubic (Catmull-Rom) interpolation on the reads.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_pitch_shift_memory_size() for the size at your sample rate (64 KB
 * at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_pitch_shift_memory_size(48000.0f);
 *   bk_pitch_shift p;
 *   bk_pitch_shift_init(&p, 48000.0f, malloc(size), size);
 *   bk_pitch_shift_set_param(&p, BK_PITCH_SHIFT_SHIFT, 7.0f);  // a fifth up
 *   bk_pitch_shift_process(&p, buf, buf, n);
 */
#ifndef BEKKR_PITCH_SHIFT_H
#define BEKKR_PITCH_SHIFT_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_pitch_shift_param {
    BK_PITCH_SHIFT_SHIFT = 0,  /* st, -24 .. 24, default 12 */
    BK_PITCH_SHIFT_MIX,        /* 0 .. 1 (dry .. shifted), default 0.5 */
    BK_PITCH_SHIFT_GRAIN,      /* s, 0.005 .. 0.093, default 0.0709 */
    BK_PITCH_SHIFT_FEEDBACK,   /* 0 .. 1, default 0 */
    BK_PITCH_SHIFT_NUM_PARAMS
} bk_pitch_shift_param;

typedef struct bk_pitch_shift {
    float  params[BK_PITCH_SHIFT_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double rate;          /* read speed, 2^(shift/12) */
    int    grain_len;     /* samples */
    int    start_offset;  /* samples behind the write head on grain restart */
    int    max_grain;     /* samples */
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double read_pos[2];
    double phase[2];      /* window phase, 0 .. 1 */
    double fb;            /* previous shifted output */
} bk_pitch_shift;

size_t bk_pitch_shift_memory_size(float sample_rate);
bk_status bk_pitch_shift_init(bk_pitch_shift *p, float sample_rate, void *memory,
                              size_t memory_size);
void  bk_pitch_shift_reset(bk_pitch_shift *p);
void  bk_pitch_shift_set_param(bk_pitch_shift *p, int param, float value);
float bk_pitch_shift_get_param(const bk_pitch_shift *p, int param);
float bk_pitch_shift_tick(bk_pitch_shift *p, float in);
void  bk_pitch_shift_process(bk_pitch_shift *p, const float *in, float *out, int frames);

extern const bk_unit_class bk_pitch_shift_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_PITCH_SHIFT_H */
