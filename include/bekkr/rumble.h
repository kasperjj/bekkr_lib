/*
 * bk_rumble — ducked sub-bass reverb tail for kicks.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The techno "rumble": a dark, saturated sub-bass tail that fills the
 * space between kicks. Put it on the kick itself (or a bus carrying it):
 * the wet tail is ducked by the input's own level, so each kick punches
 * through and the rumble swells back in behind it. Duck shape morphs the
 * recovery from a quick plateau to a slow breath that climbs into the
 * next kick. Mono in, mono out.
 *
 * Topology: four parallel feedback combs of mutually prime length
 * (about 38..64 ms), each with a one-pole lowpass (tone) and a tanh
 * saturator (drive) in its loop and a feedback gain set per comb for the
 * requested decay time. The averaged combs pass a ~21 Hz DC-blocking
 * highpass, then a gain driven by an attack/release envelope follower on
 * the input (2 ms attack, 0.15 .. 1.5 s release, with a power curve that
 * holds the duck deeper as shape rises), then a fixed 2× makeup gain.
 *
 * Memory: the comb buffers live in memory you provide; ask
 * bk_rumble_memory_size() for the size at your sample rate (about 36 KB
 * at 44.1 kHz). Lengths scale with sample rate.
 *
 * References:
 *   M. R. Schroeder, "Natural Sounding Artificial Reverberation",
 *   J. Audio Eng. Soc. 10(3), 1962.
 *
 * Example:
 *   size_t size = bk_rumble_memory_size(48000.0f);
 *   bk_rumble rb;
 *   bk_rumble_init(&rb, 48000.0f, malloc(size), size);
 *   bk_rumble_set_param(&rb, BK_RUMBLE_DECAY, 4.0f);
 *   bk_rumble_process(&rb, kick, out, n);
 */
#ifndef BEKKR_RUMBLE_H
#define BEKKR_RUMBLE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_rumble_param {
    BK_RUMBLE_DECAY = 0,   /* s, 0.5 .. 10, default 6.2: -60 dB tail time */
    BK_RUMBLE_TONE,        /* Hz, 40 .. 350, default ~76.7: in-loop lowpass */
    BK_RUMBLE_DRIVE,       /* 0 .. 1, default 0.25: loop saturation */
    BK_RUMBLE_DUCK,        /* 0 .. 1, default 0.7: duck depth */
    BK_RUMBLE_DUCK_SHAPE,  /* 0 .. 1, default 0.3: fast plateau .. slow breath */
    BK_RUMBLE_MIX,         /* 0 .. 1 (dry .. wet), default 0.35 */
    BK_RUMBLE_NUM_PARAMS
} bk_rumble_param;

#define BK_RUMBLE_COMBS 4

typedef struct bk_rumble {
    float  params[BK_RUMBLE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double fb[BK_RUMBLE_COMBS];
    double lp_coef, drive, hp_pole;
    double att_coef, rel_coef, curve_exp;
    /* combs */
    float *buf[BK_RUMBLE_COMBS];
    int    len[BK_RUMBLE_COMBS];
    int    pos[BK_RUMBLE_COMBS];
    /* state */
    double lp[BK_RUMBLE_COMBS];
    double hp_x, hp_y;
    double env;
} bk_rumble;

size_t bk_rumble_memory_size(float sample_rate);
bk_status bk_rumble_init(bk_rumble *rb, float sample_rate, void *memory, size_t memory_size);
void  bk_rumble_reset(bk_rumble *rb);
void  bk_rumble_set_param(bk_rumble *rb, int param, float value);
float bk_rumble_get_param(const bk_rumble *rb, int param);
float bk_rumble_tick(bk_rumble *rb, float in);
void  bk_rumble_process(bk_rumble *rb, const float *in, float *out, int frames);

extern const bk_unit_class bk_rumble_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_RUMBLE_H */
