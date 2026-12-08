/*
 * Chord instruments — see include/bekkr/chord_instruments.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Every instrument is a bk_patch voice inside a bk_poly; nothing here
 * does DSP of its own. Level calibration: the original summed four
 * voices × 0.3 / sqrt(4) (pad, bell: 0.15 per voice) and the noise
 * chord × 0.6 / sqrt(4) (0.3 per voice, on band-passes scaled by
 * 1/sqrt(Q) as bk_resonator is). Glide 0.045 s is the original default
 * (5 ms + 2 % of 2 s).
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/chord_instruments.h"
#include "bekkr/env_adsr.h"
#include "bekkr/fm_osc.h"
#include "bekkr/morph_osc.h"
#include "bekkr/noise.h"
#include "bekkr/patch.h"
#include "bekkr/poly.h"
#include "bekkr/resonator.h"
#include "bekkr/vca.h"

#define DEFAULT_GLIDE 0.045f

/* ── Shared voice tail: source → amp (envelope) → level → out ─────── */

typedef struct { int env, amp, lvl; } tail_nodes;

static tail_nodes add_tail(bk_patch_builder *b, int src, float level, float attack, float release) {
    tail_nodes t;
    t.env = bk_patch_add(b, &bk_env_adsr_class, "env");
    t.amp = bk_patch_add(b, &bk_vca_class, "amp");
    t.lvl = bk_patch_add(b, &bk_vca_class, "level");
    int out = bk_patch_add_output(b, "out", "Out");
    bk_patch_set(b, t.env, BK_ENV_ADSR_ATTACK, attack);
    bk_patch_set(b, t.env, BK_ENV_ADSR_SUSTAIN, 1.0f);
    bk_patch_set(b, t.env, BK_ENV_ADSR_RELEASE, release);
    bk_patch_set(b, t.env, BK_ENV_ADSR_VELOCITY, 1.0f);
    bk_patch_set(b, t.env, BK_ENV_ADSR_TRIGGER, (float)BK_ENV_LEGATO);
    bk_patch_set(b, t.amp, BK_VCA_GAIN, 0.0f);
    bk_patch_set(b, t.lvl, BK_VCA_GAIN, sqrtf(level));
    bk_patch_connect(b, src, 0, t.amp, 0);
    bk_patch_connect(b, t.amp, 0, t.lvl, 0);
    bk_patch_connect(b, t.lvl, 0, BK_PATCH_IO, out);
    bk_patch_modulate(b, t.env, 0, t.amp, BK_VCA_GAIN, 1.0f);
    return t;
}

static void expose_tail(bk_patch_builder *b, tail_nodes t) {
    bk_patch_expose(b, "level", "Level", t.lvl, BK_VCA_GAIN);
    bk_patch_expose(b, "attack", "Attack", t.env, BK_ENV_ADSR_ATTACK);
    bk_patch_expose(b, "release", "Release", t.env, BK_ENV_ADSR_RELEASE);
}

static const bk_unit_class *finish(bk_patch_builder *b) {
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) bk_patch_builder_free(b);
    return c;
}

/* ── Voices ───────────────────────────────────────────────────────── */

const bk_unit_class *bk_pad_voice_build(void) {
    bk_patch_builder *b = bk_patch_builder_new("pad_voice", "Pad Voice");
    if (!b) return NULL;
    bk_patch_describe(b, "voice",
        "One chord-pad voice: a morphing saw/triangle oscillator with legato glide "
        "and per-voice random detune, through a legato envelope.");
    int osc = bk_patch_add(b, &bk_morph_osc_class, "osc");
    bk_patch_set(b, osc, BK_MORPH_OSC_SHAPE, 2.0f);
    bk_patch_set(b, osc, BK_MORPH_OSC_DRIFT, 12.0f);
    bk_patch_set(b, osc, BK_MORPH_OSC_GLIDE, DEFAULT_GLIDE);
    tail_nodes t = add_tail(b, osc, 0.15f, 0.02f, 0.5f);
    bk_patch_expose(b, "shape", "Shape", osc, BK_MORPH_OSC_SHAPE);
    bk_patch_expose(b, "detune", "Detune", osc, BK_MORPH_OSC_DRIFT);
    bk_patch_expose(b, "glide", "Glide", osc, BK_MORPH_OSC_GLIDE);
    expose_tail(b, t);
    return finish(b);
}

const bk_unit_class *bk_bell_voice_build(void) {
    bk_patch_builder *b = bk_patch_builder_new("bell_voice", "Bell Voice");
    if (!b) return NULL;
    bk_patch_describe(b, "voice",
        "One chord-bell voice: sustained two-operator FM with legato glide, "
        "through a legato envelope.");
    bk_patch_set_references(b, "J. Chowning, \"The synthesis of complex audio spectra by "
        "means of frequency modulation\", J. Audio Eng. Soc. 21(7), 1973.");
    int osc = bk_patch_add(b, &bk_fm_osc_class, "fm");
    bk_patch_set(b, osc, BK_FM_OSC_RATIO, 2.0f);
    bk_patch_set(b, osc, BK_FM_OSC_INDEX, 4.0f);
    bk_patch_set(b, osc, BK_FM_OSC_GLIDE, DEFAULT_GLIDE);
    tail_nodes t = add_tail(b, osc, 0.15f, 0.005f, 0.4f);
    bk_patch_expose(b, "ratio", "Ratio", osc, BK_FM_OSC_RATIO);
    bk_patch_expose(b, "index", "Index", osc, BK_FM_OSC_INDEX);
    bk_patch_expose(b, "glide", "Glide", osc, BK_FM_OSC_GLIDE);
    expose_tail(b, t);
    return finish(b);
}

const bk_unit_class *bk_noise_chord_voice_build(void) {
    bk_patch_builder *b = bk_patch_builder_new("noise_chord_voice", "Noise Chord Voice");
    if (!b) return NULL;
    bk_patch_describe(b, "voice",
        "One noise-chord voice: white noise through a band-pass resonator tuned to the "
        "note, gliding legato, through a legato envelope.");
    int noise = bk_patch_add(b, &bk_noise_class, "noise");
    int res = bk_patch_add(b, &bk_resonator_class, "resonator");
    bk_patch_set(b, noise, BK_NOISE_COLOR, (float)BK_NOISE_WHITE);
    bk_patch_set(b, noise, BK_NOISE_LEVEL, 0.3f);
    bk_patch_set(b, res, BK_RESONATOR_Q, 8.0f);
    bk_patch_set(b, res, BK_RESONATOR_GLIDE, DEFAULT_GLIDE);
    bk_patch_connect(b, noise, 0, res, 0);
    /* bk_noise's white is ±level, like the original's ±1 times its
     * 0.3 per-voice level: level 0.3 gives the original's 0.3 per voice. */
    tail_nodes t = add_tail(b, res, 1.0f, 0.05f, 0.5f);
    bk_patch_expose(b, "q", "Q", res, BK_RESONATOR_Q);
    bk_patch_expose(b, "glide", "Glide", res, BK_RESONATOR_GLIDE);
    expose_tail(b, t);
    return finish(b);
}

/* ── Instruments ──────────────────────────────────────────────────── */

static const bk_unit_class *wrap(const bk_unit_class *voice, const char *id, const char *name) {
    if (!voice) return NULL;
    const bk_unit_class *poly = bk_poly_build(voice, BK_CHORD_INSTRUMENT_VOICES, id, name);
    if (!poly) bk_patch_class_free(voice);
    return poly;
}

const bk_unit_class *bk_pad_build(void) {
    return wrap(bk_pad_voice_build(), "pad", "Pad");
}

const bk_unit_class *bk_bell_build(void) {
    return wrap(bk_bell_voice_build(), "bell", "Bell");
}

const bk_unit_class *bk_noise_chord_build(void) {
    return wrap(bk_noise_chord_voice_build(), "noise_chord", "Noise Chord");
}

void bk_chord_instrument_free(const bk_unit_class *instrument) {
    const bk_unit_class *voice = bk_poly_voice(instrument);
    if (!voice) return;
    bk_poly_class_free(instrument);
    bk_patch_class_free(voice);
}

/* ── Chord following ──────────────────────────────────────────────── */

void bk_chord_follower_init(bk_chord_follower *f) {
    if (f) memset(f, 0, sizeof(*f));
}

/* Re-voicing thresholds for smooth leading: how far (mean semitones)
 * the led voices may sit above / below the fresh voicing. Fresh
 * voicings of chords high in the octave (vi, vii) sit well above the
 * led ones, so more room is allowed below. */
#define LEAD_MAX_RISE 6.0f
#define LEAD_MAX_FALL 12.0f

int bk_chord_follower_next(bk_chord_follower *f, const int *chord, int n,
                           bk_voicing voicing, int inversion, int lead,
                           int *out, int max) {
    if (!f || !chord || n <= 0 || !out || max <= 0) return 0;
    if (n > BK_HARMONY_MAX_NOTES) n = BK_HARMONY_MAX_NOTES;

    int fresh[BK_HARMONY_MAX_NOTES + 1];
    int nf = bk_chord_voice(chord, n, voicing, inversion, fresh, BK_HARMONY_MAX_NOTES + 1);
    if (nf > BK_CHORD_FOLLOW_MAX) nf = BK_CHORD_FOLLOW_MAX;
    if (nf <= 0) return 0;

    int next[BK_CHORD_FOLLOW_MAX];
    int use_fresh = 1;
    if (lead && f->num == nf) {
        bk_voice_lead_nearest(f->notes, nf, chord, n, next);
        /* Two voices on one note would merge into one poly voice: move a
         * duplicate by an octave toward where it came from. */
        for (int i = 1; i < nf; i++) {
            for (int tries = 0; tries < 4; tries++) {
                int dup = 0;
                for (int j = 0; j < i; j++) if (next[j] == next[i]) dup = 1;
                if (!dup) break;
                next[i] += ((float)next[i] <= f->notes[i]) ? 12 : -12;
            }
        }
        float mean_led = 0.0f, mean_fresh = 0.0f;
        for (int i = 0; i < nf; i++) { mean_led += (float)next[i]; mean_fresh += (float)fresh[i]; }
        float drift = (mean_led - mean_fresh) / (float)nf;
        use_fresh = drift > LEAD_MAX_RISE || drift < -LEAD_MAX_FALL;
    }
    if (use_fresh) memcpy(next, fresh, (size_t)nf * sizeof(int));

    f->num = nf;
    for (int i = 0; i < nf; i++) f->notes[i] = (float)next[i];
    int w = nf < max ? nf : max;
    memcpy(out, next, (size_t)w * sizeof(int));
    return w;
}

static int send(bk_chord_follower *f, void *poly, const int *chord, int n,
                bk_voicing voicing, int inversion, int lead, float velocity) {
    int notes[BK_CHORD_FOLLOW_MAX];
    int m = bk_chord_follower_next(f, chord, n, voicing, inversion, lead, notes, BK_CHORD_FOLLOW_MAX);
    if (m <= 0) return 0;
    float hz[BK_CHORD_FOLLOW_MAX];
    for (int i = 0; i < m; i++) hz[i] = bk_note_to_hz((float)notes[i]);
    bk_poly_set_chord(poly, hz, m, velocity);
    return m;
}

int bk_chord_follow(bk_chord_follower *f, void *poly, int key, bk_scale s,
                    int degree, int size, bk_voicing voicing, int inversion,
                    int octave, int lead, float velocity) {
    if (!f || !poly) return 0;
    int chord[BK_HARMONY_MAX_NOTES];
    int n = bk_chord_diatonic(key, s, degree, size, octave, chord, BK_HARMONY_MAX_NOTES);
    return send(f, poly, chord, n, voicing, inversion, lead, velocity);
}

int bk_chord_follow_quality(bk_chord_follower *f, void *poly, int root,
                            bk_chord_quality q, bk_voicing voicing, int inversion,
                            int octave, int lead, float velocity) {
    if (!f || !poly) return 0;
    int pc = ((root % 12) + 12) % 12;
    int chord[BK_HARMONY_MAX_NOTES];
    int n = bk_chord_from_quality(12 * (octave + 1) + pc, q, chord, BK_HARMONY_MAX_NOTES);
    return send(f, poly, chord, n, voicing, inversion, lead, velocity);
}

void bk_chord_follower_release(bk_chord_follower *f, void *poly) {
    if (poly) bk_poly_set_chord(poly, NULL, 0, 0.0f);
    bk_chord_follower_init(f);
}
