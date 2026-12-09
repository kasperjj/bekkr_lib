/*
 * A composed tune: a melody with a form, over chords that know where
 * they are going. Renders to a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Where examples/generative.c loops, this one tells a short story in
 * four four-bar sections, AA'BA:
 *
 *   chords   a Markov chain over the usual root progressions, told
 *            where each section must land: the first three on V (a half
 *            cadence, a question), the last on V then I (an answer)
 *   melody   a one-bar idea, developed into a sentence: the idea, the
 *            idea a step higher, then two fragments of it pushing on;
 *            A' is a variation of A, B a contrast derived from it. Notes
 *            on the beat move to the chord playing (the progression's
 *            harmony markers), the rest pass through the scale
 *   bass     the chord roots; drums a light euclidean groove
 *
 * Every seed is a different tune with the same shape.
 *
 * Usage: song [out.wav] [seed]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR      48000
#define BLOCK   256
#define TEMPO   96.0
#define KEY     5      /* F */
#define SCALE   BK_SCALE_MAJOR
#define SECTION 16.0   /* beats: four bars */
#define FORM    "AA'BA"

/* ── WAV output (16-bit stereo) ───────────────────────────────────── */

static void put_u32(FILE *f, unsigned v) {
    unsigned char b[4] = { v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >> 24) & 255 };
    fwrite(b, 1, 4, f);
}
static void put_u16(FILE *f, unsigned v) {
    unsigned char b[2] = { v & 255, (v >> 8) & 255 };
    fwrite(b, 1, 2, f);
}
static void write_header(FILE *f, int frames) {
    unsigned data_bytes = (unsigned)frames * 4u;
    fwrite("RIFF", 1, 4, f); put_u32(f, 36 + data_bytes);
    fwrite("WAVEfmt ", 1, 8, f); put_u32(f, 16);
    put_u16(f, 1); put_u16(f, 2); put_u32(f, SR); put_u32(f, SR * 4);
    put_u16(f, 4); put_u16(f, 16);
    fwrite("data", 1, 4, f); put_u32(f, data_bytes);
}
static void put_sample(FILE *f, float x) {
    int s = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, x)) * 32767.0f);
    put_u16(f, (unsigned)(s & 0xFFFF));
}

/* ── The mix ──────────────────────────────────────────────────────── */

typedef struct { int lead, pad, bass, kick, hat, rim, verb, echo; } strips;

static const bk_unit_class *build_mix(const bk_unit_class *lead, const bk_unit_class *pad,
                                      const bk_unit_class *bass, strips *s) {
    bk_mixer_builder *m = bk_mixer_builder_new("song", "Song");
    s->verb = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    s->echo = bk_mixer_add_bus(m, "echo", BK_MIXER_MASTER);
    s->lead = bk_mixer_add_source(m, "lead", lead, BK_MIXER_MASTER);
    s->pad  = bk_mixer_add_source(m, "pad", pad, BK_MIXER_MASTER);
    s->bass = bk_mixer_add_source(m, "bass", bass, BK_MIXER_MASTER);
    s->kick = bk_mixer_add_source(m, "kick", &bk_kick_class, BK_MIXER_MASTER);
    s->hat  = bk_mixer_add_source(m, "hat", &bk_hat_class, BK_MIXER_MASTER);
    s->rim  = bk_mixer_add_source(m, "rim", &bk_rim_class, BK_MIXER_MASTER);

    bk_mixer_source_set(m, s->lead, BK_PLUCKED_STRING_DECAY, 0.8f);
    bk_mixer_source_set(m, s->lead, BK_PLUCKED_STRING_DAMPING, 0.4f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_SHAPE, 0.3f);
    bk_mixer_source_set(m, s->kick, BK_KICK_DECAY, 0.3f);
    bk_mixer_source_set(m, s->hat, BK_HAT_DECAY, 0.03f);
    bk_mixer_source_set(m, s->rim, BK_RIM_TUNE, 1500.0f);

    bk_mixer_set(m, s->lead, BK_MIXER_LEVEL, -4.0f);
    bk_mixer_set(m, s->lead, BK_MIXER_PAN, 0.1f);
    bk_mixer_set(m, s->pad, BK_MIXER_LEVEL, -8.0f);
    bk_mixer_set(m, s->bass, BK_MIXER_LEVEL, -14.0f);
    bk_mixer_set(m, s->kick, BK_MIXER_LEVEL, -14.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_LEVEL, -14.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_PAN, 0.3f);
    bk_mixer_set(m, s->rim, BK_MIXER_LEVEL, -16.0f);
    bk_mixer_set(m, s->rim, BK_MIXER_PAN, -0.3f);

    int plate = bk_mixer_insert(m, s->verb, &bk_plate_class, "plate");
    bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
    bk_mixer_insert_set(m, plate, BK_PLATE_DECAY, 0.75f);
    int delay = bk_mixer_insert(m, s->echo, &bk_delay_class, "delay");
    bk_mixer_insert_set(m, delay, BK_DELAY_MIX, 1.0f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, (float)TEMPO));
    bk_mixer_insert_set(m, delay, BK_DELAY_FEEDBACK, 0.35f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TONE, 2500.0f);
    bk_mixer_set(m, s->verb, BK_MIXER_LEVEL, -6.0f);
    bk_mixer_set(m, s->echo, BK_MIXER_LEVEL, -10.0f);
    bk_mixer_send(m, s->lead, s->verb, -10.0f, 0);
    bk_mixer_send(m, s->lead, s->echo, -8.0f, 0);
    bk_mixer_send(m, s->pad, s->verb, -6.0f, 0);

    int lim = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_maximizer_class, "limiter");
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_DRIVE, 4.0f);
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_CEILING, -1.0f);

    const bk_unit_class *c = bk_mixer_build(m);
    if (!c) { fprintf(stderr, "mixer: %s\n", bk_mixer_error(m)); bk_mixer_builder_free(m); }
    return c;
}

/* ── Composing ────────────────────────────────────────────────────── */

static bk_sequence *compose(uint32_t seed, const strips *s, double *length) {
    const int sections = 4;
    const double end = sections * SECTION;
    bk_sequence *seq = bk_sequence_new(end + 8.0);   /* and two bars to close */
    *length = end + 8.0;

    /* chords: each section's bars, from a walk told where to land */
    bk_markov chain;
    bk_markov_harmony(&chain);
    bk_seq_place chords = { 0.0, 0.0, 4.0, 0.98, 0.6f, s->pad };
    int all[32], nall = 0;
    for (int k = 0; k < sections; k++) {
        int bars[4];
        int last = k == sections - 1;
        int start = k == 2 ? 3 : 0;                 /* B starts away from home, on IV */
        if (!bk_markov_walk(&chain, start, last ? 3 : 4, 4, bars, seed * 31u + (uint32_t)k))
            bk_markov_walk(&chain, 0, 4, 4, bars, (uint32_t)k);
        if (last) bars[3] = 0;                      /* V then I: the answer */
        for (int i = 0; i < 4; i++) all[nall++] = bars[i];
        chords.start = k * SECTION;
        chords.end = chords.start + SECTION;
        bk_seq_progression(seq, KEY, SCALE, bars, 4, 3, 3, BK_VOICING_CLOSE, 1, &chords);
    }
    chords.start = end;   /* the closing chord, held */
    chords.end = end + 8.0;
    chords.step = 8.0;
    bk_seq_progression(seq, KEY, SCALE, (int[]){ 0 }, 1, 4, 3, BK_VOICING_SPREAD, 0, &chords);

    /* melody: an idea, made into a sentence, made into a form */
    bk_motif idea, a, step, frag, close;
    bk_motif_generate(&idea, 4.0, 0.5, 5, -1, 6, 0.3f, seed);
    a = idea;                                   /* bar 1: the idea */
    step = idea;
    bk_motif_transpose(&step, 1);
    bk_motif_append(&a, &step);                 /* bar 2: again, a step higher */
    frag = idea;
    bk_motif_fragment(&frag, 0.0, 2.0);
    bk_motif_transpose(&frag, 2);
    bk_motif_append(&a, &frag);                 /* bar 3: its head, twice, pushing on */
    bk_motif_transpose(&frag, -1);
    bk_motif_append(&a, &frag);
    close = idea;                               /* bar 4: its head, then a held note */
    bk_motif_fragment(&close, 0.0, 2.0);
    bk_motif_add(&close, 2.0, 2.0, close.n ? close.notes[close.n - 1].degree : 0, 0.85f);
    close.length = 4.0;
    bk_motif_end_on(&close, 4);                 /* a question: it stops on the fifth */
    bk_motif_append(&a, &close);
    bk_motif_place at = { KEY, SCALE, 5, 0.0, s->lead, 0.85f, 0.9f, 1 };
    bk_form_place form = { at, SECTION, 0.35f, 1 };
    bk_seq_form(seq, FORM, &a, 1, &form, seed);
    bk_sequence_add_note(seq, end, 6.0, (float)bk_scale_note(KEY, SCALE, 0, 5), 0.8f, s->lead);

    /* bass: the roots, a little push before each bar */
    for (int b = 0; b < nall; b++) {
        int root = bk_scale_note(KEY, SCALE, all[b], 2);
        double t = 4.0 * b;
        bk_sequence_add_note(seq, t, 1.5, (float)root, 0.9f, s->bass);
        bk_sequence_add_note(seq, t + 2.0, 1.0, (float)root, 0.75f, s->bass);
        bk_sequence_add_note(seq, t + 3.5, 0.4, (float)bk_scale_note(KEY, SCALE, all[b] + 4, 1), 0.7f, s->bass);
    }
    bk_sequence_add_note(seq, end, 6.0, (float)bk_scale_note(KEY, SCALE, 0, 2), 0.9f, s->bass);

    /* drums: in from the second section, out for the close */
    bk_seq_place d = { SECTION, end, 0.25, 0.5, 1.0f, s->kick };
    bk_seq_euclid(seq, 16, 4, 0, &d, 60.0f);
    bk_sequence *hats = bk_sequence_new(end + 8.0);
    d.target = s->hat; d.velocity = 0.7f;
    bk_seq_euclid(hats, 16, 7, 2, &d, 60.0f);
    bk_seq_swing(hats, 0.25, 0.5f);
    bk_seq_humanize(hats, 0.006, 0.25f, seed);
    bk_sequence_merge(seq, hats, 0.0);
    bk_sequence_free(hats);
    d.target = s->rim; d.velocity = 0.8f; d.step = 1.0;
    bk_seq_rhythm(seq, (int[]){ 0, 1, 0, 1 }, 4, &d, 60.0f);   /* the backbeat */
    bk_sequence_add_note(seq, end, 0.5, 60.0f, 1.0f, s->kick);
    return seq;
}

/* ── Rendering ────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "song.wav";
    uint32_t seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1u;

    const bk_unit_class *lead = bk_poly_build(&bk_plucked_string_class, 4, "lead", "Lead");
    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *bass = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    strips s;
    const bk_unit_class *mix = lead && pad && bass ? build_mix(lead, pad, bass, &s) : NULL;
    bk_engine *e = mix ? bk_engine_new(mix, SR) : NULL;
    FILE *f = e ? fopen(path, "wb") : NULL;
    int ok = f != NULL;
    if (!ok) {
        if (e) perror(path);
        goto done;
    }
    if (mix->seed) mix->seed(bk_engine_unit(e), seed);
    double beats;
    int music = bk_engine_add_player(e);
    bk_engine_player_loop(e, music, 0);
    bk_engine_tempo(e, TEMPO, BK_NOW);
    bk_engine_queue(e, music, compose(seed, &s, &beats), BK_NOW);
    bk_engine_play(e, 1);

    const int frames = (int)(beats * 60.0 / TEMPO * SR) + 3 * SR;
    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    write_header(f, frames);
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        bk_engine_process(e, NULL, (float *[]){ ol, or_ }, n);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    fclose(f);
    printf("wrote %s: %s in %g beats at %g BPM, seed %u (peak %.2f)\n", path, FORM, beats, TEMPO,
           (unsigned)seed, peak);
done:
    bk_engine_free(e);
    bk_mixer_class_free(mix);
    bk_poly_class_free(lead);
    bk_poly_class_free(bass);
    bk_chord_instrument_free(pad);
    return ok ? 0 : 1;
}
