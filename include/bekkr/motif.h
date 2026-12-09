/*
 * Motifs and forms: short melodic ideas, developed and arranged into
 * phrases, so generative music has a shape that comes back.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A bk_motif is a few notes in scale degrees (0 = the tonic, 7 the
 * octave above, -1 the note below), with their own rhythm. Since it
 * holds degrees, not pitches, one motif plays in any key, scale or
 * octave, and every variation stays in the scale.
 *
 * Make one (bk_motif_generate, or note by note), develop it with the
 * classic variations (transpose, invert, retrograde, augment and
 * diminish, fragment, small mutations, a new ending), then write it
 * into a sequence with bk_seq_motif. With `fit` on, the notes on beats
 * move to the nearest tone of the chord playing (from the sequence's
 * harmony markers: write the chords first), keeping to the direction
 * the line moves where they can, while the notes between beats pass
 * through the scale freely: the melody follows the harmony without
 * losing its shape.
 *
 * Forms arrange motifs into a piece: bk_seq_form("AABA", ...) plays
 * section A, A again, a contrasting B and A to close. A primed letter
 * (A') is a variation of A, the same one each time it comes back; a
 * letter without a motif of its own is derived from A by contrast
 * (inverted, reversed and moved); '-' is a section of rest. The last
 * section can end on the tonic, closing the piece.
 *
 * Example: a sentence-like A section, then a form.
 *   bk_motif idea, a, b;
 *   bk_motif_generate(&idea, 4.0, 0.5, 5, -2, 5, 0.3f, seed);   // one bar
 *   a = idea;
 *   bk_motif m2 = idea;  bk_motif_transpose(&m2, 2);    // the idea, higher
 *   bk_motif_append(&a, &m2);
 *   bk_motif m3 = idea;  bk_motif_fragment(&m3, 0.0, 2.0);
 *   bk_motif_append(&a, &m3);  bk_motif_append(&a, &m3);
 *   bk_motif_end_on(&a, 0);                              // close on the tonic
 *   bk_motif_place at = { 9, BK_SCALE_MINOR, 5, 0.0, lead, 0.8f, 0.9f, 1 };
 *   bk_form_place fp = { at, 16.0, 0.3f, 1 };
 *   bk_seq_form(s, "AA'BA", &a, 1, &fp, seed);
 *
 * Off the audio thread, like the rest of bekkr/compose.h.
 */
#ifndef BEKKR_MOTIF_H
#define BEKKR_MOTIF_H

#include <stdint.h>

#include "bekkr/harmony.h"
#include "bekkr/sequence.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_MOTIF_MAX_NOTES 64

typedef struct bk_motif_note {
    double start;      /* beats from the motif's start */
    double length;     /* beats, > 0 */
    int    degree;     /* scale degree: 0 the tonic, 7 an octave up */
    float  velocity;   /* 0 .. 1 */
} bk_motif_note;

typedef struct bk_motif {
    double length;     /* beats */
    int    n;
    bk_motif_note notes[BK_MOTIF_MAX_NOTES];   /* in time order */
} bk_motif;

/* An empty motif `length` beats long. */
void bk_motif_init(bk_motif *m, double length);
/* Adds a note (kept in time order). BK_ERR_ARGUMENT if full or invalid. */
bk_status bk_motif_add(bk_motif *m, double start, double length, int degree, float velocity);

/* A new motif, `length` beats, with `notes` notes on a grid of `step`
 * beats: the first on the downbeat, the others on random steps (on
 * beats more often than between), each lasting until the next. The
 * line moves mostly by step between degrees low .. high, starting on
 * the tonic or a chord tone of it, leaping (a third to a sixth) with
 * probability `leap` and then turning back by step, as melodies
 * usually recover from a leap. */
bk_status bk_motif_generate(bk_motif *m, double length, double step, int notes, int low, int high,
                            float leap, uint32_t seed);

/* ── Variations (in place) ────────────────────────────────────────── */

/* Every note `degrees` scale steps up (or down). */
void bk_motif_transpose(bk_motif *m, int degrees);
/* Mirrored around the first note: up becomes down. */
void bk_motif_invert(bk_motif *m);
/* Backwards in time. */
void bk_motif_retrograde(bk_motif *m);
/* Times and lengths scaled by `factor` (2: augmented, 0.5: diminished). */
void bk_motif_stretch(bk_motif *m, double factor);
/* Only the notes starting in [from, to), moved to start at 0; the motif
 * becomes to - from beats long. */
void bk_motif_fragment(bk_motif *m, double from, double to);
/* Small changes for a variation that is still recognizably the same:
 * each note but the first, with probability `amount` (0 .. 1), moves a
 * step or two; with probability amount / 2 a long note is split in two
 * (the second a step away), or two short ones are joined. */
void bk_motif_mutate(bk_motif *m, float amount, uint32_t seed);
/* Moves the last note to the nearest degree of class `degree` (mod 7):
 * 0 ends on the tonic (closed, an answer), 4 on the dominant (open, a
 * question). */
void bk_motif_end_on(bk_motif *m, int degree);
/* Appends `src` after `dst` (dst's length grows by src's); notes past
 * BK_MOTIF_MAX_NOTES are dropped. */
void bk_motif_append(bk_motif *dst, const bk_motif *src);

/* ── Into a sequence ──────────────────────────────────────────────── */

typedef struct bk_motif_place {
    int      key;        /* tonic pitch class, 0 = C */
    bk_scale scale;
    int      octave;     /* degree 0 is the tonic in this octave (4: middle C's) */
    double   start;      /* beat of the motif's start */
    int      target;     /* event target */
    float    velocity;   /* scales the notes' velocities */
    float    gate;       /* scales the notes' lengths (0 .. 2; 1 as written) */
    int      fit;        /* move notes on beats to the nearest chord tone */
} bk_motif_place;

bk_status bk_seq_motif(bk_sequence *s, const bk_motif *m, const bk_motif_place *place);

/* ── Forms ────────────────────────────────────────────────────────── */

typedef struct bk_form_place {
    bk_motif_place at;   /* where the form starts, how it is played */
    double  section;     /* beats per section; a shorter motif repeats to fill it */
    float   variation;   /* how much a primed letter differs (mutate amount, per prime) */
    int     cadence;     /* end the last section on the tonic */
} bk_form_place;

/* Plays `form` (letters A .. Z, each optionally primed with ' as many
 * times as wanted; '-' rests; spaces ignored) from motifs[0 .. n): A is
 * motifs[0], B motifs[1], and so on; a letter past n is derived from A
 * by contrast. Variations and derived sections are seeded by `seed` and
 * the letter, so A' is the same every time it returns. */
bk_status bk_seq_form(bk_sequence *s, const char *form, const bk_motif *motifs, int n,
                      const bk_form_place *place, uint32_t seed);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MOTIF_H */
