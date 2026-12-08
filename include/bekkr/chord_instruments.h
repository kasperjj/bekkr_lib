/*
 * bekkr — chord instruments: pad, bell and noise chord.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Three always-on chord instruments that follow a harmony (key, scale,
 * chord degree) instead of individual notes, built entirely from units:
 * each voice is a bk_patch, the instrument is a bk_poly of eight such
 * voices, and a bk_chord_follower turns chord changes into
 * bk_poly_set_chord() calls. Common tones hold; the other voices glide
 * to their new notes over the voice's `glide` time.
 *
 * ── The instruments ──────────────────────────────────────────────────
 *
 *   pad         morph_osc → vca (env_adsr) → vca (level)
 *               A saw (shape 2) that morphs toward triangle (shape 1)
 *               or further to sine (0) and square (3). `detune` gives
 *               every voice its own random mistuning of half to all of
 *               that many cents, up or down, for a softly beating,
 *               chorused chord.
 *               Params: shape, detune, glide, level, attack, release.
 *
 *   bell        fm_osc → vca (env_adsr) → vca (level)
 *               Two-operator FM per voice (Chowning 1973): `ratio`
 *               sets the modulator against the carrier (1.5, 2.5, 3.5
 *               for bell-like shimmer, whole numbers for organ tones),
 *               `index` 0 .. 8 the brightness.
 *               Params: ratio, index, glide, level, attack, release.
 *
 *   noise_chord noise (white) → resonator → vca (env_adsr) → vca (level)
 *               White noise through a band-pass at each chord tone:
 *               low `q` is breathy wind, high `q` whistling tones.
 *               Params: q, glide, level, attack, release.
 *
 * `level` is applied squared (as bk_vca's gain). The defaults (0.39 for
 * pad and bell, 1 for the noise chord) give a four-note chord a peak
 * around 0.55–0.6 (pad, bell) or 0.15 (noise chord at q 8), leaving
 * headroom for effects.
 * Envelopes trigger legato, so chord changes never restart a voice; the
 * attack shapes the first chord and the release the last. Velocity
 * scales a new voice's level (velocity² after the VCA).
 *
 * The instruments are bk_poly classes, so every voice param keeps its
 * index (BK_PAD_*, BK_BELL_*, BK_NOISE_CHORD_* below) and the poly
 * params (unison, spread, ...) follow; see bekkr/poly.h. They can also
 * be played with plain note_on/note_off.
 *
 * ── Following a harmony ──────────────────────────────────────────────
 *
 * A bk_chord_follower remembers the notes now sounding. Each call
 * builds a chord with bekkr/harmony.h, voices it (bk_chord_voice), and
 * moves the poly there with bk_poly_set_chord:
 *
 *   lead = 0  every chord takes the exact voicing (close, spread, ...)
 *             in the given octave and inversion; the poly still moves
 *             each voice to its nearest new note, so voices glide but
 *             the register and spacing stay as chosen.
 *   lead = 1  smooth voice leading (bk_voice_lead_nearest): each voice
 *             moves to the nearest tone of the new chord, every chord
 *             tone covered, common tones held. The voicing only sets up
 *             the first chord (and the voice count); if the voices
 *             wander (on average) more than half an octave above or an
 *             octave below where the chosen voicing would put them, the
 *             chord is re-voiced fresh, so long progressions keep their
 *             register.
 *
 * Example: a I–vi–IV–V progression in C major on the pad.
 *
 *   const bk_unit_class *pad = bk_pad_build();
 *   void *p = bk_unit_new(pad, 48000.0f);
 *   bk_chord_follower f;
 *   bk_chord_follower_init(&f);
 *
 *   static const int degrees[4] = { 0, 5, 3, 4 };      // I vi IV V
 *   for (int bar = 0; bar < 4; bar++) {
 *       // triads, close voicing, root position, octave 3, smooth lead
 *       bk_chord_follow(&f, p, 0, BK_SCALE_MAJOR, degrees[bar], 3,
 *                       BK_VOICING_CLOSE, 0, 3, 1, 0.9f);
 *       pad->process(p, NULL, (float *[]){ left, right }, bar_frames);
 *   }
 *   bk_chord_follower_release(&f, p);   // voices fade over `release`
 *   ...
 *   bk_unit_free(p);
 *   bk_chord_instrument_free(pad);
 *
 * Explicit chords work the same way:
 *
 *   bk_chord_follow_quality(&f, p, 9, BK_CHORD_MIN7, BK_VOICING_DROP2,
 *                           0, 3, 1, 0.9f);           // Am7, drop 2
 *
 * Effects (reverb, delay) go after the poly; see examples/chord_pad.c.
 *
 * Building allocates and is not meant for the audio thread; following
 * chords does not allocate and is fine per chord change (not per
 * sample).
 */
#ifndef BEKKR_CHORD_INSTRUMENTS_H
#define BEKKR_CHORD_INSTRUMENTS_H

#include "bekkr/core.h"
#include "bekkr/harmony.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Voice count of the instruments built below. */
#define BK_CHORD_INSTRUMENT_VOICES 8

/* Param indices of the voices (and of the instruments, which keep them). */
typedef enum bk_pad_param {
    BK_PAD_SHAPE = 0,   /* 0 .. 3, default 2: sine, triangle, saw, square */
    BK_PAD_DETUNE,      /* cents, 0 .. 50, default 12: random per-voice detune */
    BK_PAD_GLIDE,       /* s, 0 .. 2, default 0.045: chord-change glide */
    BK_PAD_LEVEL,       /* 0 .. 1 (squared), default 0.387 */
    BK_PAD_ATTACK,      /* s, 0.0005 .. 10, default 0.02 */
    BK_PAD_RELEASE,     /* s, 0.001 .. 30, default 0.5 */
    BK_PAD_NUM_PARAMS
} bk_pad_param;

typedef enum bk_bell_param {
    BK_BELL_RATIO = 0,  /* 0.25 .. 16, default 2: modulator / carrier */
    BK_BELL_INDEX,      /* radians, 0 .. 8, default 4 */
    BK_BELL_GLIDE,      /* s, 0 .. 2, default 0.045 */
    BK_BELL_LEVEL,      /* 0 .. 1 (squared), default 0.387 */
    BK_BELL_ATTACK,     /* s, 0.0005 .. 10, default 0.005 */
    BK_BELL_RELEASE,    /* s, 0.001 .. 30, default 0.4 */
    BK_BELL_NUM_PARAMS
} bk_bell_param;

typedef enum bk_noise_chord_param {
    BK_NOISE_CHORD_Q = 0,    /* 0.5 .. 64, default 8 */
    BK_NOISE_CHORD_GLIDE,    /* s, 0 .. 2, default 0.045 */
    BK_NOISE_CHORD_LEVEL,    /* 0 .. 1 (squared), default 1 */
    BK_NOISE_CHORD_ATTACK,   /* s, 0.0005 .. 10, default 0.05 */
    BK_NOISE_CHORD_RELEASE,  /* s, 0.001 .. 30, default 0.5 */
    BK_NOISE_CHORD_NUM_PARAMS
} bk_noise_chord_param;

/* ── Voices (bk_patch classes) ──────────────────────────────────────
 *
 * One voice each; useful on their own, or to wrap in your own bk_poly.
 * NULL on allocation failure. Free with bk_patch_class_free() after
 * freeing every instance (and any poly built on it). */
const bk_unit_class *bk_pad_voice_build(void);
const bk_unit_class *bk_bell_voice_build(void);
const bk_unit_class *bk_noise_chord_voice_build(void);

/* ── Instruments (bk_poly classes) ──────────────────────────────────
 *
 * A bk_poly of BK_CHORD_INSTRUMENT_VOICES voices around a freshly built
 * voice. NULL on allocation failure. Free with bk_chord_instrument_free()
 * after freeing every instance. */
const bk_unit_class *bk_pad_build(void);
const bk_unit_class *bk_bell_build(void);
const bk_unit_class *bk_noise_chord_build(void);

/* Free an instrument from bk_pad_build / bk_bell_build /
 * bk_noise_chord_build: the poly class, then its voice class. Ignores
 * NULL and classes it did not build. */
void bk_chord_instrument_free(const bk_unit_class *instrument);

/* ── Chord following ──────────────────────────────────────────────── */

/* Most voices a follower tracks. */
#define BK_CHORD_FOLLOW_MAX 8

/* Caller-owned state: the notes now sounding. Plain data; copy or
 * reset it freely. */
typedef struct bk_chord_follower {
    int   num;                          /* notes sounding; 0 = none yet */
    float notes[BK_CHORD_FOLLOW_MAX];   /* MIDI notes, one per voice */
} bk_chord_follower;

void bk_chord_follower_init(bk_chord_follower *f);

/* The core step, without a poly: voice `chord` (n MIDI notes in any
 * order, e.g. from bk_chord_diatonic) with `voicing` and `inversion`,
 * apply voice leading from the follower's notes when `lead` is nonzero
 * (see above), store the result in the follower and copy it to `out`
 * (capacity `max`, MIDI notes). Returns the number of notes (at most
 * BK_CHORD_FOLLOW_MAX), 0 on bad arguments. */
int bk_chord_follower_next(bk_chord_follower *f, const int *chord, int n,
                           bk_voicing voicing, int inversion, int lead,
                           int *out, int max);

/* Move `poly` (an instance of a bk_poly class, e.g. bk_pad_build) to
 * the diatonic chord on scale degree `degree` of `key` (pitch class,
 * 0 = C) in scale `s`, `size` notes stacked in thirds (3 triad, 4
 * seventh, ...), voiced with `voicing` and `inversion` from `octave`
 * (4 = the octave of middle C). New voices start at `velocity`. Returns
 * the number of notes sent. */
int bk_chord_follow(bk_chord_follower *f, void *poly, int key, bk_scale s,
                    int degree, int size, bk_voicing voicing, int inversion,
                    int octave, int lead, float velocity);

/* Same with an explicit chord: quality `q` on root pitch class `root`
 * (0 = C) in `octave`. */
int bk_chord_follow_quality(bk_chord_follower *f, void *poly, int root,
                            bk_chord_quality q, bk_voicing voicing, int inversion,
                            int octave, int lead, float velocity);

/* Release the chord (voices fade over their release) and forget it, so
 * the next chord starts fresh. */
void bk_chord_follower_release(bk_chord_follower *f, void *poly);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CHORD_INSTRUMENTS_H */
