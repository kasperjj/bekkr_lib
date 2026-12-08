/*
 * bk_room — small mono room reverb.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A small room around one voice, where a hall or plate puts a space
 * around the whole mix. Keeps the dry punch up front with a short,
 * diffuse tail behind it. Size runs from a tight booth to a small hall,
 * damping darkens the tail toward "further away". Mix is cheap to
 * modulate, so an LFO or envelope can swell the room in and out. Mono in,
 * mono out: pan it afterwards to place the room in the stereo field.
 *
 * Topology: two series Schroeder allpass diffusers feed a four-line
 * feedback delay network (mutually prime lengths, about 34..84 ms) with
 * a one-pole damping lowpass on every read tap and an orthonormal 4×4
 * Hadamard feedback matrix. The output is the energy-normalized sum of
 * the four damped taps.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_room_memory_size() for the size at your sample rate (about 43 KB at
 * 44.1 kHz). Lengths scale with sample rate so the voicing holds.
 *
 * References:
 *   J.-M. Jot and A. Chaigne, "Digital delay networks for designing
 *   artificial reverberators", 90th AES Convention, 1991.
 *   M. R. Schroeder, "Natural Sounding Artificial Reverberation",
 *   J. Audio Eng. Soc. 10(3), 1962.
 *
 * Example:
 *   size_t size = bk_room_memory_size(48000.0f);
 *   bk_room rm;
 *   bk_room_init(&rm, 48000.0f, malloc(size), size);
 *   bk_room_set_param(&rm, BK_ROOM_SIZE, 0.3f);
 *   bk_room_process(&rm, buf, buf, n);    // in place
 */
#ifndef BEKKR_ROOM_H
#define BEKKR_ROOM_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_room_param {
    BK_ROOM_SIZE = 0,   /* 0 .. 1, default 0.5: booth .. small hall */
    BK_ROOM_DECAY,      /* 0 .. 1, default 0.6: tail length */
    BK_ROOM_DAMPING,    /* 0 .. 1, default 0.3: HF loss in the tail */
    BK_ROOM_MIX,        /* 0 .. 1 (dry .. wet), default 0.25 */
    BK_ROOM_NUM_PARAMS
} bk_room_param;

typedef struct bk_room {
    float  params[BK_ROOM_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double decay, size_factor, damp_alpha;
    /* lines */
    float *dly[4];
    int    dly_len[4];
    int    dly_pos[4];
    float *diff[2];
    int    diff_len[2];
    int    diff_pos[2];
    /* state */
    double damp[4];
} bk_room;

size_t bk_room_memory_size(float sample_rate);
bk_status bk_room_init(bk_room *rm, float sample_rate, void *memory, size_t memory_size);
void  bk_room_reset(bk_room *rm);
void  bk_room_set_param(bk_room *rm, int param, float value);
float bk_room_get_param(const bk_room *rm, int param);
float bk_room_tick(bk_room *rm, float in);
void  bk_room_process(bk_room *rm, const float *in, float *out, int frames);

extern const bk_unit_class bk_room_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ROOM_H */
