/*
 * bk_comb_resonator — tuned comb resonator that follows notes.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Audio passing through rings at a chosen pitch: drum hits, noise, even
 * reverb tails get pulled into a tonal ring. Send it notes (note_on or
 * the frequency param) so it stays in tune with the music; tune offsets
 * that pitch in semitones. Decay sets the ring length, damping softens
 * the ring over time (plucked-string style), mix blends dry and ringing
 * signal. Place it after drums or noise to turn percussive material
 * into pitched drones, or after a synth to add a tuned phantom voice.
 * Mono in, mono out.
 *
 * Topology: a delay line of one period (Hermite-interpolated read) with
 * a one-pole lowpass and tanh-limited gain in the feedback path; the
 * output is the filtered delay tap. Pitch is limited to 20 .. 4000 Hz.
 *
 * Memory: the delay line lives in memory you provide; ask
 * bk_comb_resonator_memory_size() (about 8 KB at 44.1 kHz).
 *
 * References:
 *   K. Karplus and A. Strong, "Digital synthesis of plucked-string and
 *   drum timbres", Computer Music Journal 7(2), 1983.
 *
 * Example:
 *   size_t size = bk_comb_resonator_memory_size(48000.0f);
 *   bk_comb_resonator c;
 *   bk_comb_resonator_init(&c, 48000.0f, malloc(size), size);
 *   bk_comb_resonator_set_param(&c, BK_COMB_RESONATOR_FREQUENCY, bk_note_to_hz(45));
 *   bk_comb_resonator_process(&c, drums, out, n);
 */
#ifndef BEKKR_COMB_RESONATOR_H
#define BEKKR_COMB_RESONATOR_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_comb_resonator_param {
    BK_COMB_RESONATOR_FREQUENCY = 0,  /* Hz, 8 .. 12544, default 440: base pitch */
    BK_COMB_RESONATOR_TUNE,           /* st, -24 .. 24, default 0 */
    BK_COMB_RESONATOR_DECAY,          /* 0 .. 1, default 0.6 */
    BK_COMB_RESONATOR_DAMPING,        /* 0 .. 1, default 0.3 */
    BK_COMB_RESONATOR_MIX,            /* 0 .. 1 (dry .. wet), default 0.6 */
    BK_COMB_RESONATOR_NUM_PARAMS
} bk_comb_resonator_param;

typedef struct bk_comb_resonator {
    float  params[BK_COMB_RESONATOR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double delay;       /* samples */
    double lp_coef;
    double feedback;
    /* buffer */
    float *buf;
    int    len;
    /* state */
    int    pos;
    double lp;
} bk_comb_resonator;

size_t bk_comb_resonator_memory_size(float sample_rate);
bk_status bk_comb_resonator_init(bk_comb_resonator *c, float sample_rate,
                                 void *memory, size_t memory_size);
void  bk_comb_resonator_reset(bk_comb_resonator *c);
void  bk_comb_resonator_set_param(bk_comb_resonator *c, int param, float value);
float bk_comb_resonator_get_param(const bk_comb_resonator *c, int param);
float bk_comb_resonator_tick(bk_comb_resonator *c, float in);
void  bk_comb_resonator_process(bk_comb_resonator *c, const float *in, float *out, int frames);

extern const bk_unit_class bk_comb_resonator_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_COMB_RESONATOR_H */
