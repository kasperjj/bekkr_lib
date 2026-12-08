/*
 * bk_fm_voice — two-operator FM voice with its own decay envelopes.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * The classic digital FM sound in one self-contained voice: electric
 * pianos, tines, bells, plucked basses and clangy metallic hits. A
 * modulator sine at `ratio` × the note frequency bends the phase of a
 * carrier sine; `index` sets how far, from a pure sine to a bright,
 * harmonically dense tone. Integer ratios give in-tune, harmonic
 * timbres; half-integer ratios add bell and clang. The modulator has
 * its own envelope, usually shorter than the amp envelope, so notes
 * start bright and mellow as they ring: the iconic "tine". Defaults
 * aim at an electric piano. Generator: no input, mono output; peaks at
 * the note velocity.
 *
 * Topology: out = amp_env · sin(2π·φc + index · mod_env · sin(2π·φm)),
 * φm running at ratio × the carrier frequency. Both envelopes are
 * one-pole exponential decays started by note_on.
 *
 * Notes: note_on retunes, restarts both phases (consistent attack) and
 * fires both envelopes, with velocity setting the amp envelope's start.
 * The voice always decays on its own; there is no note_off.
 *
 * References:
 *   J. Chowning, "The synthesis of complex audio spectra by means of
 *   frequency modulation", J. Audio Eng. Soc. 21(7), 1973.
 *
 * Example:
 *   bk_fm_voice v;
 *   bk_fm_voice_init(&v, 48000.0f);
 *   bk_fm_voice_set_param(&v, BK_FM_VOICE_RATIO, BK_FM_VOICE_RATIO_3_5);  // bell
 *   bk_fm_voice_note_on(&v, bk_note_to_hz(72), 0.8f);
 *   bk_fm_voice_process(&v, out, n);
 */
#ifndef BEKKR_FM_VOICE_H
#define BEKKR_FM_VOICE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_fm_voice_param {
    BK_FM_VOICE_RATIO = 0,   /* enum bk_fm_voice_ratio, default 2 */
    BK_FM_VOICE_INDEX,       /* radians, 0 .. 7.5, default 3: modulation depth */
    BK_FM_VOICE_DECAY,       /* s, 0.05 .. 3, default 0.7875: amp time constant */
    BK_FM_VOICE_MOD_DECAY,   /* s, 0.02 .. 1, default 0.1082: modulator time constant */
    BK_FM_VOICE_BEND,        /* semitones, -12 .. 12, default 0 */
    BK_FM_VOICE_NUM_PARAMS
} bk_fm_voice_param;

/* Modulator : carrier frequency ratios. */
typedef enum bk_fm_voice_ratio {
    BK_FM_VOICE_RATIO_0_5 = 0,
    BK_FM_VOICE_RATIO_1,
    BK_FM_VOICE_RATIO_1_5,
    BK_FM_VOICE_RATIO_2,
    BK_FM_VOICE_RATIO_2_5,
    BK_FM_VOICE_RATIO_3,
    BK_FM_VOICE_RATIO_3_5,
    BK_FM_VOICE_RATIO_4,
    BK_FM_VOICE_RATIO_5,
    BK_FM_VOICE_RATIO_6,
    BK_FM_VOICE_RATIO_7,
    BK_FM_VOICE_RATIO_8
} bk_fm_voice_ratio;

typedef struct bk_fm_voice {
    float  params[BK_FM_VOICE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double ratio, bend_mult;
    double amp_coef, mod_coef;
    /* state */
    double freq;                  /* last note frequency */
    double carrier_phase, mod_phase;
    double amp_env, mod_env;
} bk_fm_voice;

bk_status bk_fm_voice_init(bk_fm_voice *v, float sample_rate);
/* Silence the voice and zero the phases. */
void  bk_fm_voice_reset(bk_fm_voice *v);
void  bk_fm_voice_set_param(bk_fm_voice *v, int param, float value);
float bk_fm_voice_get_param(const bk_fm_voice *v, int param);
/* Strike a note at `frequency` Hz; `velocity` 0 .. 1 is the peak level. */
void  bk_fm_voice_note_on(bk_fm_voice *v, float frequency, float velocity);
float bk_fm_voice_tick(bk_fm_voice *v);
void  bk_fm_voice_process(bk_fm_voice *v, float *out, int frames);
/* Nonzero while the note is still sounding (amp envelope above -80 dB). */
int   bk_fm_voice_active(const bk_fm_voice *v);

extern const bk_unit_class bk_fm_voice_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_FM_VOICE_H */
