/*
 * bk_tape_echo — echo with tape-transport character.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A feedback echo whose read head wobbles like a tape transport: a slow
 * wow (0.7 Hz) and a faster flutter (6 Hz) bend the pitch of the
 * repeats. One "age" control sets the condition of the tape: fresh tape
 * at 0 is clean and bright, worn tape at 1 drifts audibly in pitch and
 * loses top end on every repeat. Repeats saturate softly at high
 * feedback rather than running away. Mono in, mono out.
 *
 * Topology: delay line with a Hermite-interpolated read modulated by two
 * sine LFOs → one-pole lowpass (darker with age) → wet; the loop writes
 * input + tanh-saturated wet · feedback.
 *
 * Memory: the delay line lives in memory you provide. Its size sets the
 * longest possible delay; bk_tape_echo_memory_size() tells you how much
 * to allocate for a given maximum. Times beyond what fits are clamped.
 *
 * Tempo sync is up to the host: bk_beats_to_seconds(0.5f, bpm) gives an
 * eighth note.
 *
 * Example:
 *   size_t size = bk_tape_echo_memory_size(48000.0f, 1.0f);
 *   bk_tape_echo e;
 *   bk_tape_echo_init(&e, 48000.0f, malloc(size), size);
 *   bk_tape_echo_set_param(&e, BK_TAPE_ECHO_TIME, bk_beats_to_seconds(0.75f, 120.0f));
 *   bk_tape_echo_process(&e, buf, buf, n);
 */
#ifndef BEKKR_TAPE_ECHO_H
#define BEKKR_TAPE_ECHO_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_tape_echo_param {
    BK_TAPE_ECHO_TIME = 0,   /* s, 0.001 .. 2, default 0.25 */
    BK_TAPE_ECHO_FEEDBACK,   /* 0 .. 1, default 0.35 */
    BK_TAPE_ECHO_AGE,        /* 0 .. 1, default 0.3: wow/flutter depth + darkening */
    BK_TAPE_ECHO_MIX,        /* 0 .. 1 (dry .. wet), default 0.4 */
    BK_TAPE_ECHO_NUM_PARAMS
} bk_tape_echo_param;

/* Maximum delay the generic interface (bk_tape_echo_class) allocates for. */
#define BK_TAPE_ECHO_GENERIC_MAX_TIME 2.0f

typedef struct bk_tape_echo {
    float  params[BK_TAPE_ECHO_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double base_delay;   /* samples */
    double wow_depth;    /* samples at age 1 */
    double flutter_depth;
    double lp_coef;
    /* state */
    float *buf;
    int    buf_len;
    int    write;
    double lp;
    double wow_phase, flutter_phase;
} bk_tape_echo;

/* Bytes needed for a delay line of up to `max_time` seconds. */
size_t bk_tape_echo_memory_size(float sample_rate, float max_time);

/* `memory` must stay valid for the echo's lifetime and be at least
 * bk_tape_echo_memory_size(sample_rate, 0.001f) bytes. */
bk_status bk_tape_echo_init(bk_tape_echo *e, float sample_rate, void *memory, size_t memory_size);
void  bk_tape_echo_reset(bk_tape_echo *e);
void  bk_tape_echo_set_param(bk_tape_echo *e, int param, float value);
float bk_tape_echo_get_param(const bk_tape_echo *e, int param);
/* Longest delay the provided memory allows, in seconds. */
float bk_tape_echo_max_time(const bk_tape_echo *e);
float bk_tape_echo_tick(bk_tape_echo *e, float in);
void  bk_tape_echo_process(bk_tape_echo *e, const float *in, float *out, int frames);

extern const bk_unit_class bk_tape_echo_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_TAPE_ECHO_H */
