/*
 * bk_reverse — reverse delay.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Records the input continuously and plays it back in reversed chunks:
 * each chunk plays the audio of the previous chunk window backwards, so
 * every phrase comes back as a swelling, inside-out echo. Time sets the
 * chunk length, feedback sends the reversed signal back into the
 * recording for stacked layers of reversal, and tone darkens the
 * reversed signal for a warm, vintage-tape colour. Short fades at the
 * chunk edges mask the splices. Most evocative on melodic and sustained
 * material; drums tend to lose their character backwards. Mono in, mono
 * out.
 *
 * Topology: 2 s ring buffer written with clip(input + feedback · wet);
 * a read head walks backwards from the newest sample for one chunk,
 * 10 ms linear fades at both ends, one-pole lowpass, dry/wet mix.
 *
 * Memory: the buffer lives in memory you provide; ask
 * bk_reverse_memory_size() (about 350 KB at 44.1 kHz).
 *
 * Example:
 *   size_t size = bk_reverse_memory_size(48000.0f);
 *   bk_reverse r;
 *   bk_reverse_init(&r, 48000.0f, malloc(size), size);
 *   bk_reverse_set_param(&r, BK_REVERSE_TIME, bk_beats_to_seconds(2.0f, 120.0f));
 *   bk_reverse_process(&r, buf, buf, n);
 */
#ifndef BEKKR_REVERSE_H
#define BEKKR_REVERSE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_reverse_param {
    BK_REVERSE_TIME = 0,   /* s, 0.1 .. 2, default 0.575: chunk length */
    BK_REVERSE_FEEDBACK,   /* 0 .. 1, default 0 */
    BK_REVERSE_TONE,       /* 0 .. 1, default 0.3: 0 bright .. 1 dark */
    BK_REVERSE_MIX,        /* 0 .. 1 (dry .. wet), default 0.5 */
    BK_REVERSE_NUM_PARAMS
} bk_reverse_param;

typedef struct bk_reverse {
    float  params[BK_REVERSE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    int    chunk_target;   /* samples */
    int    fade_len;       /* 10 ms, samples */
    double lp_coef;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double read_pos;
    int    chunk_left;
    int    chunk_len;
    double lp;
    double fb;
} bk_reverse;

size_t bk_reverse_memory_size(float sample_rate);
bk_status bk_reverse_init(bk_reverse *r, float sample_rate, void *memory, size_t memory_size);
void  bk_reverse_reset(bk_reverse *r);
void  bk_reverse_set_param(bk_reverse *r, int param, float value);
float bk_reverse_get_param(const bk_reverse *r, int param);
float bk_reverse_tick(bk_reverse *r, float in);
void  bk_reverse_process(bk_reverse *r, const float *in, float *out, int frames);

extern const bk_unit_class bk_reverse_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_REVERSE_H */
