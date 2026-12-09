/*
 * bk_blown_pipe — wind-instrument physical model.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * An air jet blown across a pipe: flute, recorder and pan-pipe tones
 * through to hollow, reedy, clarinet-like ones, with breath noise in
 * the sound. Breath is how hard you blow: louder, noisier and a little
 * brighter. Embouchure is how the jet meets the edge: low aims it off
 * centre for a soft, breathy flute with even harmonics; high centres it
 * and drives it hard for a hollow, square, reedy tone of odd harmonics.
 * Damping darkens the pipe. Velocity scales the breath. Sustains while
 * the note is held. Generator: no input, mono output; silent until the
 * first note.
 *
 * Topology: a digital waveguide flute after Cook. A bore delay line
 * (one period round trip) is closed by an open-end reflection with a
 * loss g < 1, a damping lowpass and a DC blocker. Half of the returning
 * wave goes straight back into the bore; the other half disturbs the
 * jet, which travels for half a period (a jet delay line with a gentle
 * lowpass), then is deflected into or out of the pipe by a saturating
 * sigmoid, offset by the embouchure, scaled by the breath, and fed back
 * into the bore together with breath turbulence. The jet's gain is set
 * relative to the loop's own losses at the played pitch, so every note
 * and setting speaks, in tune and at the same strength; the sigmoid
 * saturates at the breath level and the passive loop loses energy every
 * round trip, so the output is bounded by design: peaks stay below
 * about ±1 at breath and velocity 1, with no limiter.
 *
 * The DC blocker is part of the model, not a patch: an off-centre jet
 * rectifies part of the oscillation into a steady flow, and an open
 * pipe cannot hold a static pressure, so the open end must reflect no
 * DC (Cook's flute has the same blocker). Without it that steady
 * component would accumulate in the loop. Its phase is compensated in
 * the bore length, so it does not detune low notes.
 *
 * Notes: note_on starts blowing at the new pitch; on a note already
 * sounding it changes pitch legato. note_off stops the breath over
 * ~20 ms and the pipe falls silent (60 dB in 0.15 .. 0.3 s, depending
 * on damping). Through the generic class, note_off acts only for the
 * note now playing; bk_blown_pipe_note_off() stops whatever is playing.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_blown_pipe_memory_size() (about 33 KB at 44.1 kHz, enough for
 * notes down to about 11 Hz).
 *
 * References:
 *   P. R. Cook, "Real Sound Synthesis for Interactive Applications",
 *   A K Peters, 2002 (waveguide flute: jet and bore delays).
 *   J. O. Smith, "Physical modeling using digital waveguides",
 *   Computer Music Journal 16(4), 1992.
 *   N. H. Fletcher and T. D. Rossing, "The Physics of Musical
 *   Instruments", 2nd ed., Springer, 1998 (jet offset and harmonics).
 *
 * Example:
 *   size_t size = bk_blown_pipe_memory_size(48000.0f);
 *   bk_blown_pipe p;
 *   bk_blown_pipe_init(&p, 48000.0f, malloc(size), size);
 *   bk_blown_pipe_note_on(&p, bk_note_to_hz(67), 1.0f);
 *   bk_blown_pipe_process(&p, out, n);
 *   bk_blown_pipe_note_off(&p);
 */
#ifndef BEKKR_BLOWN_PIPE_H
#define BEKKR_BLOWN_PIPE_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_blown_pipe_param {
    BK_BLOWN_PIPE_BREATH = 0,   /* 0 .. 1, default 0.6: blowing pressure */
    BK_BLOWN_PIPE_EMBOUCHURE,   /* 0 .. 1, default 0.4: soft/breathy .. hard/reedy */
    BK_BLOWN_PIPE_DAMPING,      /* 0 .. 1, default 0.3: high-frequency loss */
    BK_BLOWN_PIPE_NUM_PARAMS
} bk_blown_pipe_param;

/* Fractional delay line shared by the waveguide voices. Private. */
#ifndef BK_VOICE_DELAY_DEFINED
#define BK_VOICE_DELAY_DEFINED
typedef struct bk_voice_delay {
    float *buf;
    int    len;
    int    w;
} bk_voice_delay;
#endif

typedef struct bk_blown_pipe {
    float  params[BK_BLOWN_PIPE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double noise_gain, margin, offset, jet_bias, harmonics, gain_held, t60_free;
    double env_coef, gain_coef, dc_coef;
    double lp_coef, jlp_coef, bore_len, jet_len, jet_gain, gain_free;   /* per pitch */
    double loss, threshold;   /* per pitch: loop loss, jet slope that just sustains */
    /* state */
    bk_voice_delay bore, jet;
    uint32_t seed, rng;
    double lp;             /* end-reflection lowpass */
    double jlp;            /* jet lowpass */
    double dc_x, dc_y;     /* in-loop DC blocker */
    double note_freq;      /* 0 = no note yet */
    double velocity;
    double breath;         /* smoothed blowing pressure */
    double gain;           /* smoothed loop gain */
    int    active;         /* breath on */
    int    quiet;          /* consecutive near-silent samples after release */
} bk_blown_pipe;

size_t bk_blown_pipe_memory_size(float sample_rate);
bk_status bk_blown_pipe_init(bk_blown_pipe *p, float sample_rate,
                             void *memory, size_t memory_size);
/* Silence the pipe, forget the note and restart the breath noise from
 * the seed. */
void  bk_blown_pipe_reset(bk_blown_pipe *p);
/* Seed the breath noise (0 = default). The sequence restarts from it
 * now and on every reset. */
void  bk_blown_pipe_seed(bk_blown_pipe *p, uint32_t seed);
void  bk_blown_pipe_set_param(bk_blown_pipe *p, int param, float value);
float bk_blown_pipe_get_param(const bk_blown_pipe *p, int param);
/* Start blowing at `frequency` Hz (legato if a note is sounding).
 * `velocity` 0 .. 1 scales the breath. */
void  bk_blown_pipe_note_on(bk_blown_pipe *p, float frequency, float velocity);
/* Stop the breath; the pipe falls silent. */
void  bk_blown_pipe_note_off(bk_blown_pipe *p);
float bk_blown_pipe_tick(bk_blown_pipe *p);
void  bk_blown_pipe_process(bk_blown_pipe *p, float *out, int frames);
/* Nonzero while breath is on or the bore is still ringing (until it
 * has stayed below -100 dB for a full trip round the delay line). */
int   bk_blown_pipe_active(const bk_blown_pipe *p);

extern const bk_unit_class bk_blown_pipe_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BLOWN_PIPE_H */
