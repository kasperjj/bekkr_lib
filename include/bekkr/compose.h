/*
 * Composition tools: generate and transform bk_sequence contents for
 * generative music in code.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Generators add notes (or automation points) to a sequence; transforms
 * change a sequence's notes in place. Everything random takes a seed and
 * is repeatable: the same seed gives the same result on every platform.
 * Transforms work on the whole sequence, so give each part its own
 * sequence and combine them with bk_sequence_merge, or play each with
 * its own player. All of it runs off the audio thread: change a clone of
 * a playing sequence and queue it (see bekkr/sequence.h).
 *
 * Example: a euclidean hat over a walking bassline, re-rolled each loop.
 *   bk_seq_place hat = { 0.0, 16.0, 0.25, 0.5, 0.7f, hat_strip };
 *   bk_seq_euclid(s, 16, 7, 2, &hat, 42.0f);
 *   int pulse[4] = { 1, 0, 1, 1 };
 *   bk_seq_place bass = { 0.0, 16.0, 0.5, 0.9, 0.9f, bass_strip };
 *   bk_seq_walk(s, 0, BK_SCALE_DORIAN, 2, -3, 7, 2, pulse, 4, &bass, seed);
 *   bk_seq_humanize(s, 0.01, 0.15f, seed);
 */
#ifndef BEKKR_COMPOSE_H
#define BEKKR_COMPOSE_H

#include <stdint.h>

#include "bekkr/harmony.h"
#include "bekkr/sequence.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where a generator puts its notes: steps of `step` beats from `start`
 * up to `end` (end <= start means the sequence's length), each note
 * `gate` steps long (> 0; 1 is legato, above 1 overlaps), at `velocity`,
 * for event `target`. */
typedef struct bk_seq_place {
    double start, end;
    double step;
    double gate;
    float  velocity;
    int    target;
} bk_seq_place;

/* ── Rhythm ───────────────────────────────────────────────────────── */

/* Writes a euclidean rhythm into hits[0 .. steps): `pulses` hits spread
 * as evenly as possible over `steps` (1 .. 1024), the first on step 0,
 * then the whole pattern moved `rotation` steps later (negative:
 * earlier). E(3, 8) is x..x..x.; E(5, 8) x.xx.xx.. Returns the pulses
 * placed (clamped to 0 .. steps), or -1 on bad arguments.
 * G. Toussaint, "The Euclidean Algorithm Generates Traditional Musical
 * Rhythms", Proc. BRIDGES, 2005. */
int bk_euclid(int *hits, int steps, int pulses, int rotation);

/* A note of `key` on every nonzero step of hits[0 .. steps), the
 * pattern repeated from place->start to place->end. */
bk_status bk_seq_rhythm(bk_sequence *s, const int *hits, int steps, const bk_seq_place *place,
                        float key);
/* bk_euclid then bk_seq_rhythm. */
bk_status bk_seq_euclid(bk_sequence *s, int steps, int pulses, int rotation,
                        const bk_seq_place *place, float key);

/* ── Melody and harmony ───────────────────────────────────────────── */

typedef enum bk_arp_pattern {
    BK_ARP_UP = 0,
    BK_ARP_DOWN,
    BK_ARP_UP_DOWN,    /* up then down, not repeating the top and bottom */
    BK_ARP_RANDOM,     /* any tone each step */
    BK_ARP_AS_GIVEN    /* in the order of `chord` */
} bk_arp_pattern;

/* Arpeggiates `chord` (n notes, any order; n >= 1) over `octaves`
 * octaves (>= 1), one tone per step. `seed` is used by BK_ARP_RANDOM. */
bk_status bk_seq_arpeggio(bk_sequence *s, const int *chord, int n, bk_arp_pattern pattern,
                          int octaves, const bk_seq_place *place, uint32_t seed);

/* Block chords: the diatonic chords on `degrees` (n of them; see
 * bk_chord_diatonic for key, scale, size and octave), each lasting
 * place->step beats from place->start, voiced with `voicing`. With
 * `voice_lead` nonzero, each chord after the first instead moves the
 * previous chord's voices to the nearest tones of the new one
 * (bk_voice_lead_nearest). The progression repeats until place->end.
 * Writes a harmony marker for each chord. */
bk_status bk_seq_progression(bk_sequence *s, int key, bk_scale scale, const int *degrees, int n,
                             int size, int octave, bk_voicing voicing, int voice_lead,
                             const bk_seq_place *place);

/* A random walk through the scale on a rhythm: a note on every nonzero
 * step of hits[0 .. steps) (NULL: every step), starting on degree 0 of
 * `octave` and moving up to `max_step` degrees each note, kept within
 * degrees low .. high (reflected at the edges). */
bk_status bk_seq_walk(bk_sequence *s, int key, bk_scale scale, int octave, int low, int high,
                      int max_step, const int *hits, int steps, const bk_seq_place *place,
                      uint32_t seed);

/* ── Transforms ───────────────────────────────────────────────────── */
/* Notes moved before beat 0 or past the length wrap around, so loops
 * stay tight. */

void bk_seq_transpose(bk_sequence *s, float semitones);
/* Moves each note `degrees` scale steps; notes outside the scale snap to
 * the nearest scale note first. */
void bk_seq_transpose_scale(bk_sequence *s, int key, bk_scale scale, int degrees);
/* Pulls starts toward the nearest multiple of `grid` beats; strength 0
 * leaves them, 1 snaps them. */
void bk_seq_quantize(bk_sequence *s, double grid, float strength);
/* Delays notes on the odd steps of `grid` (e.g. 0.5 for eighths) by
 * amount × grid / 3: 0 is straight, 1 a triplet shuffle. */
void bk_seq_swing(bk_sequence *s, double grid, float amount);
/* Random timing (up to ± `timing` beats) and velocity (scaled by up to
 * 1 ± `velocity`, clamped to 0 .. 1). */
void bk_seq_humanize(bk_sequence *s, double timing, float velocity, uint32_t seed);
/* Keeps each note with probability `keep` (0 .. 1). */
void bk_seq_thin(bk_sequence *s, float keep, uint32_t seed);
/* Multiplies velocities by `scale` and adds `offset`, clamped to 0 .. 1. */
void bk_seq_velocity(bk_sequence *s, float scale, float offset);

/* ── Automation ───────────────────────────────────────────────────── */

/* A move from `from` at `start` to `to` at `end` (replacing points
 * there). */
bk_status bk_seq_ramp(bk_sequence *s, int lane, double start, double end, float from, float to,
                      bk_seq_curve curve);

typedef enum bk_seq_wave {
    BK_SEQ_WAVE_SINE = 0,       /* starts at lo, peaks at half a period */
    BK_SEQ_WAVE_TRIANGLE,       /* likewise, in straight lines */
    BK_SEQ_WAVE_SAW,            /* lo to hi over each period, then back */
    BK_SEQ_WAVE_RANDOM_STEPS,   /* a new random value every period */
    BK_SEQ_WAVE_RANDOM_SMOOTH   /* random values every period, eased between */
} bk_seq_wave;

/* Fills `lane` from `start` to `end` with a wave between lo and hi,
 * `period` beats long, as breakpoints. */
bk_status bk_seq_lane_wave(bk_sequence *s, int lane, bk_seq_wave wave, double start, double end,
                           double period, float lo, float hi, uint32_t seed);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_COMPOSE_H */
