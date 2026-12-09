/*
 * bk_vocoder — eight-band channel vocoder.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Makes one sound talk like another. Eight bands listen to the
 * modulator and stamp its spectral shape onto the carrier: the
 * modulator's rhythm and articulation, the carrier's timbre. A saw,
 * saw stack or noise carrier vocoded by drums becomes a talking machine;
 * a noise chord shaped by a melodic line becomes a breathing ghost
 * choir. The carrier needs harmonic content to carve: saws, noise and
 * pads work, a pure sine has nothing to give.
 *
 * Inputs: in[0] = carrier (what you hear), in[1] = modulator (what
 * shapes it). Mono out. Feed the same signal to both to vocode a sound
 * with itself.
 *
 * Topology: per band (octaves from 80 Hz to 10240 Hz), a Q-normalised
 * state-variable bandpass on the modulator feeds a peak-style envelope
 * follower (release four times slower than attack); the same bandpass
 * on the carrier is scaled by that envelope. Bands are summed with
 * fixed make-up gain and mixed with the dry carrier.
 *
 * References:
 *   H. Dudley, "Remaking speech", J. Acoust. Soc. Am. 11(2), 1939.
 *   V. Zavalishin, "The Art of VA Filter Design", 2012.
 *
 * Example:
 *   bk_vocoder v;
 *   bk_vocoder_init(&v, 48000.0f);
 *   bk_vocoder_set_param(&v, BK_VOCODER_RESPONSE, 0.01f);   // articulate
 *   bk_vocoder_process(&v, synth, voice, out, n);
 */
#ifndef BEKKR_VOCODER_H
#define BEKKR_VOCODER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_vocoder_param {
    BK_VOCODER_RESPONSE = 0,  /* s, 0.003 .. 0.053, default 0.033: envelope attack */
    BK_VOCODER_Q,             /* 2 .. 12, default 7 */
    BK_VOCODER_MIX,           /* 0 .. 1 (dry carrier .. vocoded), default 1 */
    BK_VOCODER_NUM_PARAMS
} bk_vocoder_param;

#define BK_VOCODER_BANDS 8

typedef struct bk_vocoder {
    float  params[BK_VOCODER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double g[BK_VOCODER_BANDS];
    double coef[BK_VOCODER_BANDS][4];   /* k, a1, a2, a3 */
    double attack, release;             /* envelope coefficients */
    /* state */
    double mod_ic[BK_VOCODER_BANDS][2];
    double car_ic[BK_VOCODER_BANDS][2];
    double env[BK_VOCODER_BANDS];
} bk_vocoder;

bk_status bk_vocoder_init(bk_vocoder *v, float sample_rate);
void  bk_vocoder_reset(bk_vocoder *v);
void  bk_vocoder_set_param(bk_vocoder *v, int param, float value);
float bk_vocoder_get_param(const bk_vocoder *v, int param);
float bk_vocoder_tick(bk_vocoder *v, float carrier, float modulator);
void  bk_vocoder_process(bk_vocoder *v, const float *carrier, const float *modulator,
                         float *out, int frames);

extern const bk_unit_class bk_vocoder_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_VOCODER_H */
