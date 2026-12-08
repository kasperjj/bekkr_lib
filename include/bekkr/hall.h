/*
 * bk_hall — stereo feedback-delay-network hall reverb.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A big, smooth concert-hall wash that blooms gradually and decays
 * evenly. It sits behind the mix as one coherent space, where a plate
 * jumps in front of it. Size scales the room from a tight chamber to a
 * full hall (modulating it bends pitch, tape-style); damping rolls the
 * highs off as the tail decays, so high values read as warm and distant.
 * Stereo in (summed to mono into the network), stereo out. Best used as
 * a send or on a whole mix.
 *
 * Topology: three series Schroeder allpass diffusers smear the input,
 * which then feeds eight parallel delay lines of mutually prime length
 * (about 41..119 ms). Each line is read at a size-scaled tap through a
 * one-pole damping lowpass; the eight damped taps are mixed by an
 * orthonormal 8×8 Hadamard matrix, scaled by the decay gain and written
 * back together with the input. Three of the read taps drift slowly
 * (±3 samples at sub-Hz rates) so long tails don't turn metallic. Left
 * and right outputs are two different ± combinations of the same taps.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_hall_memory_size() for the size at your sample rate (about 110 KB
 * at 44.1 kHz). Lengths scale with sample rate so the voicing holds.
 *
 * References:
 *   J.-M. Jot and A. Chaigne, "Digital delay networks for designing
 *   artificial reverberators", 90th AES Convention, 1991.
 *   M. R. Schroeder, "Natural Sounding Artificial Reverberation",
 *   J. Audio Eng. Soc. 10(3), 1962.
 *
 * Example:
 *   size_t size = bk_hall_memory_size(48000.0f);
 *   bk_hall h;
 *   bk_hall_init(&h, 48000.0f, malloc(size), size);
 *   bk_hall_set_param(&h, BK_HALL_MIX, 1.0f);   // on a send
 *   bk_hall_process(&h, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_HALL_H
#define BEKKR_HALL_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_hall_param {
    BK_HALL_DECAY = 0,  /* 0 .. 1, default 0.7: tail length */
    BK_HALL_SIZE,       /* 0 .. 1, default 0.7: chamber .. hall */
    BK_HALL_DAMPING,    /* 0 .. 1, default 0.3: HF loss in the tail */
    BK_HALL_MIX,        /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_HALL_NUM_PARAMS
} bk_hall_param;

#define BK_HALL_LINES 8

typedef struct bk_hall {
    float  params[BK_HALL_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double decay, size_factor, damp_alpha;
    double lfo_depth;   /* samples */
    double lfo_inc;
    /* lines */
    float *dly[BK_HALL_LINES];
    int    dly_len[BK_HALL_LINES];
    int    dly_pos[BK_HALL_LINES];
    float *diff[3];
    int    diff_len[3];
    int    diff_pos[3];
    /* state */
    double damp[BK_HALL_LINES];
    double lfo_phase;
} bk_hall;

size_t bk_hall_memory_size(float sample_rate);
bk_status bk_hall_init(bk_hall *h, float sample_rate, void *memory, size_t memory_size);
void  bk_hall_reset(bk_hall *h);
void  bk_hall_set_param(bk_hall *h, int param, float value);
float bk_hall_get_param(const bk_hall *h, int param);
/* One stereo frame, in place. */
void  bk_hall_tick(bk_hall *h, float *l, float *r);
void  bk_hall_process(bk_hall *h, const float *in_l, const float *in_r,
                      float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_hall_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_HALL_H */
