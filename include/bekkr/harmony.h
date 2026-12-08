/*
 * bekkr — harmony helpers: scales, chords, voicings, voice leading.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Stateless functions for turning keys, scale degrees and chord symbols
 * into notes for oscillators, pads and arpeggiators. Nothing here
 * allocates or keeps state; every function is safe to call from the
 * audio thread.
 *
 * ── Conventions ────────────────────────────────────────────────────────
 *
 * Notes are MIDI note numbers (60 = middle C, 69 = A4 = 440 Hz); turn
 * them into Hz with bk_note_to_hz(). Notes may go below 0 or above 127;
 * nothing here clamps them.
 *
 * A key is a pitch class: 0 = C, 1 = C#, ... 11 = B. Any integer works
 * and wraps (12 = C, -1 = B).
 *
 * Octaves follow scientific pitch notation, where C4 is middle C: the
 * note for pitch class `pc` in octave `o` is 12 * (o + 1) + pc, so
 * octave 4, key C gives 60 and octave -1 starts at note 0.
 *
 * Scale degrees and chord-tone indices count from 0: degree 0 is the
 * tonic, 1 the second, 4 the fifth. They may be any integer: degree 7
 * is the tonic an octave up, degree -1 the leading tone an octave down.
 *
 * Functions that fill an array take its capacity `max`, write at most
 * that many notes and return how many they wrote (0 on a NULL array or
 * max <= 0). Out-of-range enum values fall back to the first value (the
 * major scale, the major triad, close voicing); the *_name functions
 * return NULL for them, so you can loop until NULL.
 *
 * Example: a ii–V–I in C major, four voices, smoothly voice-led.
 *
 *   int chord[4], notes[4];
 *   float voices[4];
 *
 *   // ii7 (Dm7) in close position around octave 3: D3 F3 A3 C4
 *   bk_chord_diatonic(0, BK_SCALE_MAJOR, 1, 4, 3, chord, 4);
 *   bk_chord_voice(chord, 4, BK_VOICING_CLOSE, 0, notes, 4);
 *   for (int i = 0; i < 4; i++) voices[i] = (float)notes[i];
 *
 *   // V7 (G7), then Imaj7 (Cmaj7): each voice moves to the nearest
 *   // tone of the next chord, every chord tone covered.
 *   bk_chord_diatonic(0, BK_SCALE_MAJOR, 4, 4, 3, chord, 4);
 *   bk_voice_lead_nearest(voices, 4, chord, 4, notes);   // D3 F3 G3 B3
 *   for (int i = 0; i < 4; i++) voices[i] = (float)notes[i];
 *
 *   bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 4, 3, chord, 4);
 *   bk_voice_lead_nearest(voices, 4, chord, 4, notes);   // C3 E3 G3 B3
 *
 * notes[i] is where voice i goes next, so a pad can glide oscillator i
 * from voices[i] to bk_note_to_hz(notes[i]). Common tones hold (D, F
 * into G7; G, B into Cmaj7) and every other voice moves by a step.
 */
#ifndef BEKKR_HARMONY_H
#define BEKKR_HARMONY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Largest chord the chord and voicing functions handle; extra input
 * notes are ignored. */
#define BK_HARMONY_MAX_NOTES 16

/* ── Scales ───────────────────────────────────────────────────────── */

/* Seven-note scales: the seven modes of the major scale (major =
 * Ionian, minor = Aeolian) plus harmonic and melodic minor. */
typedef enum bk_scale {
    BK_SCALE_MAJOR = 0,       /* 0 2 4 5 7 9 11  (Ionian) */
    BK_SCALE_MINOR,           /* 0 2 3 5 7 8 10  (natural minor, Aeolian) */
    BK_SCALE_DORIAN,          /* 0 2 3 5 7 9 10  minor with a bright 6th */
    BK_SCALE_PHRYGIAN,        /* 0 1 3 5 7 8 10  minor with a dark b2 */
    BK_SCALE_LYDIAN,          /* 0 2 4 6 7 9 11  major with a floating #4 */
    BK_SCALE_MIXOLYDIAN,      /* 0 2 4 5 7 9 10  major with a bluesy b7 */
    BK_SCALE_LOCRIAN,         /* 0 1 3 5 6 8 10  diminished, unstable */
    BK_SCALE_HARMONIC_MINOR,  /* 0 2 3 5 7 8 11  minor with a leading tone */
    BK_SCALE_MELODIC_MINOR,   /* 0 2 3 5 7 9 11  ascending ("jazz") melodic minor */
    BK_SCALE_COUNT
} bk_scale;

/* Display name ("major", "harmonic minor", ...), or NULL if out of range. */
const char *bk_scale_name(bk_scale s);

/* Semitones above the tonic of scale degree `degree`, octaves included:
 * degree 2 of major is 4, degree 7 is 12, degree -1 is -1. */
int bk_scale_interval(bk_scale s, int degree);

/* MIDI note of `degree` in scale `s` on tonic `key`, starting from the
 * tonic in `octave`: bk_scale_note(0, BK_SCALE_MAJOR, 0, 4) = 60 (C4),
 * degree 4 = 67 (G4), degree 7 = 72 (C5), degree -1 = 59 (B3). */
int bk_scale_note(int key, bk_scale s, int degree, int octave);

/* Nonzero if `note`'s pitch class belongs to the scale. */
int bk_scale_contains(int key, bk_scale s, int note);

/* Nearest in-scale note to `note` (fractional, e.g. a pitch CV). An
 * exact tie between two scale notes goes to the lower one, so a
 * quantizer fed a slow upward ramp switches at the midpoint and stays
 * put on it. */
int bk_scale_quantize(float note, int key, bk_scale s);

/* ── Chord qualities ──────────────────────────────────────────────── */

typedef enum bk_chord_quality {
    BK_CHORD_NONE = -1,     /* returned by bk_chord_diatonic_quality only */
    BK_CHORD_MAJOR = 0,     /* "maj"     0 4 7 */
    BK_CHORD_MINOR,         /* "min"     0 3 7 */
    BK_CHORD_DOM7,          /* "7"       0 4 7 10 */
    BK_CHORD_MAJ7,          /* "maj7"    0 4 7 11 */
    BK_CHORD_MIN7,          /* "m7"      0 3 7 10 */
    BK_CHORD_DIM,           /* "dim"     0 3 6 */
    BK_CHORD_HALF_DIM,      /* "m7b5"    0 3 6 10 (half-diminished) */
    BK_CHORD_DIM7,          /* "dim7"    0 3 6 9 */
    BK_CHORD_AUG,           /* "aug"     0 4 8 */
    BK_CHORD_SUS2,          /* "sus2"    0 2 7 */
    BK_CHORD_SUS4,          /* "sus4"    0 5 7 */
    BK_CHORD_MAJ6,          /* "6"       0 4 7 9 */
    BK_CHORD_MIN6,          /* "m6"      0 3 7 9 */
    BK_CHORD_ADD9,          /* "add9"    0 4 7 14 */
    BK_CHORD_DOM9,          /* "9"       0 4 7 10 14 */
    BK_CHORD_MAJ9,          /* "maj9"    0 4 7 11 14 */
    BK_CHORD_MIN9,          /* "m9"      0 3 7 10 14 */
    BK_CHORD_MIN_MAJ7,      /* "m(maj7)" 0 3 7 11 (i7 of harmonic/melodic minor) */
    BK_CHORD_AUG_MAJ7,      /* "maj7#5"  0 4 8 11 (III7 of harmonic/melodic minor) */
    BK_CHORD_QUALITY_COUNT
} bk_chord_quality;

/* Short chord-symbol suffix ("maj", "m7", "m7b5", ...), or NULL if out
 * of range. */
const char *bk_chord_quality_name(bk_chord_quality q);

/* Number of notes in a chord of quality `q` (3, 4 or 5). */
int bk_chord_quality_size(bk_chord_quality q);

/* Root-position notes of quality `q` on `root_note`, ascending: e.g.
 * (60, BK_CHORD_DOM7) → 60 64 67 70. Returns the number written. */
int bk_chord_from_quality(int root_note, bk_chord_quality q, int *out, int max);

/* ── Diatonic chords ──────────────────────────────────────────────── */

/* The chord built on scale degree `degree` by stacking thirds within
 * the scale (every other scale note): size 3 is a triad, 4 a seventh
 * chord, 5 a ninth, up to 7 (thirteenth, every scale note). `size` is
 * clamped to 1 .. 7. The root sits at bk_scale_note(key, s, degree,
 * octave); notes come out ascending in root position. In C major,
 * degree 1 size 3 is D F A (ii), degree 4 size 4 is G B D F (V7),
 * degree 6 size 3 is B D F (vii°). Returns the number written. */
int bk_chord_diatonic(int key, bk_scale s, int degree, int size, int octave,
                      int *out, int max);

/* Quality of that diatonic chord (independent of key and octave), or
 * BK_CHORD_NONE when it isn't one of the qualities above (most ninths
 * and every size other than 3, 4 or 5). Major: I maj, ii min, iii min,
 * IV maj, V maj, vi min, vii dim; sevenths: maj7 m7 m7 maj7 7 m7 m7b5. */
bk_chord_quality bk_chord_diatonic_quality(bk_scale s, int degree, int size);

/* ── Voicings ─────────────────────────────────────────────────────── */

/* How a chord's notes are spread over the keyboard. The voicings work
 * on positions in the (inverted) close chord: position 0 is its bass,
 * 1 the next note up, and so on. For a root-position triad that is
 * root, third, fifth. */
typedef enum bk_voicing {
    BK_VOICING_CLOSE = 0,  /* as close as possible: C E G */
    BK_VOICING_SPREAD,     /* open: bass, fifth (position 2), the others
                            * an octave up, bass doubled two octaves up:
                            * C3 G3 E4 C5. One note more than the chord. */
    BK_VOICING_WIDE,       /* bass and fifth an octave down under the
                            * chord without its bass: C2 G2 E3 G3. Deep
                            * and full; one note more than the chord. */
    BK_VOICING_DROP2,      /* close, second note from the top dropped an
                            * octave: C E G B → G2 C3 E3 B3. Needs 3+
                            * notes, else same as close. */
    BK_VOICING_DROP3,      /* close, third note from the top dropped an
                            * octave: C E G B → E2 C3 G3 B3. Needs 4+
                            * notes, else same as close. */
    BK_VOICING_COUNT
} bk_voicing;

const char *bk_voicing_name(bk_voicing v);

/* Voice `notes` (any order; typically the output of bk_chord_* above).
 * The notes are sorted, then `inversion` k > 0 raises the lowest note
 * an octave k times (1 = first inversion: E G C; k = n is the chord an
 * octave up); k < 0 lowers the highest note an octave -k times. Then
 * the voicing is applied to the result. Output is sorted ascending. Returns the number written: n for close and drop
 * voicings, n + 1 for spread and wide (capped at max). */
int bk_chord_voice(const int *notes, int n, bk_voicing v, int inversion,
                   int *out, int max);

/* The k-th chord tone counted upward from the lowest note, continuing
 * through octaves, for arpeggiators: with C E G, index 0 1 2 3 4 → C E G
 * C' E', index -1 → G below. `notes` may be in any order. The chord
 * repeats every octave, or every two octaves if it spans an octave or
 * more (ninths), so the sequence always rises with the index. Returns
 * 0 if notes is NULL or n <= 0. */
int bk_chord_tone(const int *notes, int n, int index);

/* ── Voice leading ────────────────────────────────────────────────── */

/* Move `n_voices` sounding voices to a new chord with the least total
 * motion (sum of |semitones| moved). `current` holds each voice's
 * present pitch; fractional values (a voice mid-glide) are fine. On
 * return out[i] is the note voice i should move to.
 *
 * bk_voice_lead takes `target` as exact notes (a voicing you chose).
 * bk_voice_lead_nearest takes `chord` as pitch classes: any octave of
 * any chord tone will do, so each voice finds the nearest one. This is
 * classic smooth voice leading: common tones hold, the other voices
 * move by step (C E G → F major gives C F A).
 *
 * Differing sizes:
 *   more voices than tones: every tone is covered at least once; the
 *     extra voices double whichever tone is cheapest to reach.
 *   fewer voices than tones: each voice takes a different tone; the
 *     tones that are left over are dropped (whichever leaves the least
 *     motion).
 * The result is exactly optimal. Ties are broken deterministically:
 * earlier voices prefer earlier targets / chord tones (so a doubled
 * voice prefers the root when the chord is given root first), and a
 * voice exactly a tritone from two octaves of a tone goes down. Up to
 * BK_HARMONY_MAX_NOTES voices and 8 targets / distinct pitch classes;
 * extra targets are ignored and extra voices keep their (rounded) pitch.
 * Cost grows as voices × 2^tones × tones (at most ~33 000 steps, about
 * 17 KB of stack): fine per chord change, not per sample. Returns the number of voices written. */
int bk_voice_lead(const float *current, int n_voices,
                  const int *target, int n_target, int *out);
int bk_voice_lead_nearest(const float *current, int n_voices,
                          const int *chord, int n_chord, int *out);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_HARMONY_H */
