/*
 * bk_swell_echo — long, blooming ambient echo.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A long delay (0.1 to 2 s, free time, not tempo-synced) tuned for
 * ambient and cinematic washes. Every repeat passes through diffusion
 * and a soft fuzz inside the feedback loop, so echoes progressively
 * smear into a softer, grittier cloud. The wet signal then goes through
 * a slow-attack envelope follower: sharp transients are held back until
 * the envelope catches up, so each echo fades in ("blooms") rather than
 * snapping on. Mono in, mono out.
 *
 * Topology: delay line read → three series Schroeder allpasses (gain set
 * by character) → small-signal-unity biased tanh → fixed one-pole
 * damping → written back with feedback. The loop output is the wet
 * signal; a level follower with slow attack and fast release limits its
 * gain to env/|x| (never above 1) before the dry/wet mix.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_swell_echo_memory_size() for the size at your sample rate (about
 * 350 KB at 44.1 kHz).
 *
 * References:
 *   M. R. Schroeder, "Natural Sounding Artificial Reverberation",
 *   J. Audio Eng. Soc. 10(3), 1962 (allpass diffusers).
 *
 * Example:
 *   size_t size = bk_swell_echo_memory_size(48000.0f);
 *   bk_swell_echo s;
 *   bk_swell_echo_init(&s, 48000.0f, malloc(size), size);
 *   bk_swell_echo_set_param(&s, BK_SWELL_ECHO_TIME, 0.9f);
 *   bk_swell_echo_process(&s, buf, buf, n);
 */
#ifndef BEKKR_SWELL_ECHO_H
#define BEKKR_SWELL_ECHO_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_swell_echo_param {
    BK_SWELL_ECHO_TIME = 0,   /* s, 0.1 .. 2, default ~0.603 */
    BK_SWELL_ECHO_FEEDBACK,   /* 0 .. 1, default 0.35 */
    BK_SWELL_ECHO_SWELL,      /* 0 .. 1, default 0.5: how slowly echoes fade in */
    BK_SWELL_ECHO_CHARACTER,  /* 0 .. 1, default 0.3: diffusion + fuzz */
    BK_SWELL_ECHO_MIX,        /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_SWELL_ECHO_NUM_PARAMS
} bk_swell_echo_param;

/* A circular buffer inside the echo. Private. */
typedef struct bk_swell_echo_line {
    float *buf;
    int    len;
    int    pos;
} bk_swell_echo_line;

typedef struct bk_swell_echo {
    float  params[BK_SWELL_ECHO_NUM_PARAMS];
    double sample_rate;
    /* derived */
    int    delay;           /* samples */
    double diff_g, drive, bias, s_tb, fuzz_norm;
    double fb;
    double atk;             /* swell envelope attack coefficient */
    double rel, damp;       /* fixed coefficients rescaled to the rate */
    /* lines (host memory) */
    bk_swell_echo_line line, ap[3];
    /* runtime state */
    double damp_state;
    double env;
} bk_swell_echo;

size_t bk_swell_echo_memory_size(float sample_rate);
bk_status bk_swell_echo_init(bk_swell_echo *s, float sample_rate, void *memory,
                             size_t memory_size);
void  bk_swell_echo_reset(bk_swell_echo *s);
void  bk_swell_echo_set_param(bk_swell_echo *s, int param, float value);
float bk_swell_echo_get_param(const bk_swell_echo *s, int param);
float bk_swell_echo_tick(bk_swell_echo *s, float in);
void  bk_swell_echo_process(bk_swell_echo *s, const float *in, float *out, int frames);

extern const bk_unit_class bk_swell_echo_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SWELL_ECHO_H */
