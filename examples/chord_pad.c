/*
 * Renders a I–vi–IV–V progression in C major on the chord pad and writes
 * it to a 16-bit stereo WAV file:
 *
 *   chord follower → pad (bk_poly of pad voices) → effects patch (plate)
 *
 * The pad follows the harmony with smooth voice leading: common tones
 * hold, the other voices glide to their new notes. The shape slowly
 * morphs from saw toward triangle over the piece. After the last chord
 * the pad is released and the reverb tail rings out.
 *
 * Usage: chord_pad [out.wav]
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"
#include "bekkr/chord_instruments.h"
#include "bekkr/patch.h"
#include "bekkr/plate.h"

#define SR    48000
#define BLOCK 256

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

/* Effects after the poly, built as a patch: stereo in → plate → out. */
static const bk_unit_class *build_effects(void) {
    bk_patch_builder *b = bk_patch_builder_new("pad_fx", "Pad Effects");
    int in_l = bk_patch_add_input(b, "in_left", "In L");
    int in_r = bk_patch_add_input(b, "in_right", "In R");
    int out_l = bk_patch_add_output(b, "out_left", "Out L");
    int out_r = bk_patch_add_output(b, "out_right", "Out R");
    int plate = bk_patch_add(b, &bk_plate_class, "plate");
    bk_patch_set(b, plate, BK_PLATE_DECAY, 0.8f);
    bk_patch_set(b, plate, BK_PLATE_MIX, 0.35f);
    bk_patch_connect(b, BK_PATCH_IO, in_l, plate, 0);
    bk_patch_connect(b, BK_PATCH_IO, in_r, plate, 1);
    bk_patch_connect(b, plate, 0, BK_PATCH_IO, out_l);
    bk_patch_connect(b, plate, 1, BK_PATCH_IO, out_r);
    const bk_unit_class *fx = bk_patch_build(b);
    if (!fx) {
        fprintf(stderr, "effects patch: %s\n", bk_patch_error(b));
        bk_patch_builder_free(b);
    }
    return fx;
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "chord_pad.wav";
    const float bpm = 80.0f;
    const int bar_frames = (int)(bk_beats_to_seconds(4.0f, bpm) * SR);   /* 3 s */
    static const int degrees[4] = { 0, 5, 3, 4 };                          /* I vi IV V */
    const int bars = 8;                                                    /* twice through */
    const int tail_frames = 4 * SR;
    const int frames = bars * bar_frames + tail_frames;

    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *fx = build_effects();
    if (!pad || !fx) return 1;
    void *p = bk_unit_new(pad, SR);
    void *e = bk_unit_new(fx, SR);
    if (!p || !e) return 1;

    pad->set_param(p, BK_PAD_GLIDE, 0.12f);     /* slow, audible slides */
    pad->set_param(p, BK_PAD_DETUNE, 15.0f);
    pad->set_param(p, BK_PAD_ATTACK, 0.6f);
    pad->set_param(p, BK_PAD_RELEASE, 2.0f);

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }
    write_header(f, frames);

    bk_chord_follower follow;
    bk_chord_follower_init(&follow);

    float pl[BLOCK], pr[BLOCK], ol[BLOCK], or_[BLOCK];
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        /* Chord changes on bar lines (BLOCK divides the bar closely
         * enough; a host would split the block at the exact frame). */
        int bar = pos / bar_frames;
        if (pos % bar_frames < BLOCK) {
            if (bar < bars) {
                /* Seventh chords on the second pass, close voicing,
                 * octave 3, smooth voice leading. */
                int size = bar < 4 ? 3 : 4;
                bk_chord_follow(&follow, p, 0, BK_SCALE_MAJOR, degrees[bar % 4], size,
                                BK_VOICING_CLOSE, 0, 3, 1, 0.9f);
            } else if (bar == bars) {
                bk_chord_follower_release(&follow, p);
            }
        }
        /* Morph saw (2) → triangle (1) over the progression. */
        float t = fminf(1.0f, (float)pos / (float)(bars * bar_frames));
        pad->set_param(p, BK_PAD_SHAPE, 2.0f - t);

        pad->process(p, NULL, (float *[]){ pl, pr }, n);
        fx->process(e, (const float *[]){ pl, pr }, (float *[]){ ol, or_ }, n);
        for (int i = 0; i < n; i++) {
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    fclose(f);

    bk_unit_free(e);
    bk_unit_free(p);
    bk_patch_class_free(fx);
    bk_chord_instrument_free(pad);
    printf("wrote %s\n", path);
    return 0;
}
