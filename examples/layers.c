/*
 * Layered voices and a split instrument, built only from units, patches
 * and note zones. Renders a short piece to a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   keys voice (one poly voice per note, three layers inside):
 *     soft   triangle, slow attack     velocity 0 .. 0.75  (crossfades out)
 *     hard   FM bell, fast decay       velocity 0.45 .. 1  (crossfades in)
 *     air    saw, an octave up, +7 cents, enters 0.2 s late,
 *            only above G3 (fading in over an octave)
 *
 *   instrument (one patch):
 *     keys   8-voice poly of the keys voice, notes from F3 up,
 *            spread across the stereo field  → plate reverb
 *     bass   legato mono sub oscillator, notes below F3, gliding  → dry
 *
 * The first four bars are played softly, the last four hard, so the
 * velocity crossfade between the layers is audible.
 *
 * Usage: layers [out.wav]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "bekkr/bekkr.h"

#define SR    48000
#define BLOCK 256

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

/* ── Voices ───────────────────────────────────────────────────────── */

typedef struct { float a, d, s, r, velocity, level; } env_shape;

/* One layer: a note-following oscillator through an enveloped VCA and a
 * level. `osc` is any unit that takes notes and has one output; params
 * are (index, value) pairs ending with index -1. */
static const bk_unit_class *build_layer(const char *id, const bk_unit_class *osc,
                                        const float *params, env_shape e) {
    bk_patch_builder *b = bk_patch_builder_new(id, id);
    int o   = bk_patch_add(b, osc, "osc");
    int env = bk_patch_add(b, &bk_env_adsr_class, "env");
    int vca = bk_patch_add(b, &bk_vca_class, "vca");
    int lvl = bk_patch_add(b, &bk_gain_class, "level");
    for (int i = 0; params[i] >= 0.0f; i += 2) bk_patch_set(b, o, (int)params[i], params[i + 1]);
    bk_patch_set(b, env, BK_ENV_ADSR_ATTACK, e.a);
    bk_patch_set(b, env, BK_ENV_ADSR_DECAY, e.d);
    bk_patch_set(b, env, BK_ENV_ADSR_SUSTAIN, e.s);
    bk_patch_set(b, env, BK_ENV_ADSR_RELEASE, e.r);
    bk_patch_set(b, env, BK_ENV_ADSR_VELOCITY, e.velocity);
    bk_patch_set(b, vca, BK_VCA_GAIN, 0.0f);
    bk_patch_set(b, lvl, BK_GAIN_GAIN, e.level);
    bk_patch_connect(b, o, 0, vca, 0);
    bk_patch_connect(b, vca, 0, lvl, 0);
    bk_patch_connect(b, lvl, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    bk_patch_modulate(b, env, 0, vca, BK_VCA_GAIN, 1.0f);
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) { fprintf(stderr, "%s: %s\n", id, bk_patch_error(b)); bk_patch_builder_free(b); }
    return c;
}

typedef struct { const bk_unit_class *soft, *hard, *air, *keys, *keys_poly, *bass_poly, *inst; } instrument;

static const bk_unit_class *build_keys(instrument *in) {
    const float soft_p[] = { BK_MORPH_OSC_SHAPE, 1.0f, -1 };                    /* triangle */
    const float hard_p[] = { BK_FM_OSC_RATIO, 3.5f, BK_FM_OSC_INDEX, 3.0f, -1 };  /* bell */
    const float air_p[]  = { BK_MORPH_OSC_SHAPE, 2.0f, BK_MORPH_OSC_DETUNE, 7.0f, -1 };
    in->soft = build_layer("soft", &bk_morph_osc_class, soft_p,
                           (env_shape){ 0.08f, 0.5f, 0.8f, 0.8f, 0.5f, 0.42f });
    in->hard = build_layer("hard", &bk_fm_osc_class, hard_p,
                           (env_shape){ 0.002f, 0.9f, 0.0f, 0.4f, 1.0f, 0.26f });
    in->air  = build_layer("air", &bk_morph_osc_class, air_p,
                           (env_shape){ 1.2f, 1.0f, 1.0f, 1.2f, 0.0f, 0.17f });
    if (!in->soft || !in->hard || !in->air) return NULL;

    bk_patch_builder *b = bk_patch_builder_new("layered_keys", "Layered Keys");
    int soft = bk_patch_add(b, in->soft, "soft");
    int hard = bk_patch_add(b, in->hard, "hard");
    int air  = bk_patch_add(b, in->air, "air");
    int out  = bk_patch_add_output(b, "out", "Out");
    bk_patch_connect(b, soft, 0, BK_PATCH_IO, out);
    bk_patch_connect(b, hard, 0, BK_PATCH_IO, out);
    bk_patch_connect(b, air, 0, BK_PATCH_IO, out);

    bk_note_zone z = BK_NOTE_ZONE_ALL;
    z.vel_hi = 0.75f; z.vel_fade = 0.35f;
    bk_patch_note_zone(b, soft, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.vel_lo = 0.45f; z.vel_fade = 0.35f;
    bk_patch_note_zone(b, hard, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_lo = 55.0f; z.key_fade = 12.0f; z.transpose = 12.0f; z.delay = 0.2f;
    bk_patch_note_zone(b, air, &z);
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) { fprintf(stderr, "keys: %s\n", bk_patch_error(b)); bk_patch_builder_free(b); }
    return c;
}

static const bk_unit_class *build_instrument(instrument *in) {
    in->keys = build_keys(in);
    if (!in->keys) return NULL;
    in->keys_poly = bk_poly_build(in->keys, 8, "keys", "Keys");
    in->bass_poly = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    if (!in->keys_poly || !in->bass_poly) return NULL;

    bk_patch_builder *b = bk_patch_builder_new("split", "Keys over Bass");
    int keys  = bk_patch_add(b, in->keys_poly, "keys");
    int bass  = bk_patch_add(b, in->bass_poly, "bass");
    int plate = bk_patch_add(b, &bk_plate_class, "plate");
    int ol = bk_patch_add_output(b, "out_left", "Out L");
    int or_ = bk_patch_add_output(b, "out_right", "Out R");

    const bk_unit_class *kp = in->keys_poly, *bp = in->bass_poly;
    bk_patch_set(b, keys, bk_poly_param_index(kp, BK_POLY_PAN_MODE), BK_POLY_PAN_SPREAD);
    bk_patch_set(b, keys, bk_poly_param_index(kp, BK_POLY_PAN_AMOUNT), 0.6f);
    bk_patch_set(b, bass, bk_poly_param_index(bp, BK_POLY_MODE), BK_POLY_MODE_LEGATO);
    bk_patch_set(b, bass, BK_SUB_OSC_GLIDE, 0.06f);
    bk_patch_set(b, bass, BK_SUB_OSC_OCTAVE, 0.0f);
    bk_patch_set(b, bass, BK_SUB_OSC_SHAPE, 0.3f);
    bk_patch_set(b, bass, BK_SUB_OSC_LEVEL, 0.6f);
    bk_patch_set(b, plate, BK_PLATE_MIX, 0.35f);

    bk_note_zone z = BK_NOTE_ZONE_ALL;
    z.key_lo = 53.0f;                          /* F3 and up */
    bk_patch_note_zone(b, keys, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_hi = 52.0f;                          /* below F3 */
    bk_patch_note_zone(b, bass, &z);

    bk_patch_connect(b, keys, 0, plate, 0);
    bk_patch_connect(b, keys, 1, plate, 1);
    bk_patch_connect(b, plate, 0, BK_PATCH_IO, ol);
    bk_patch_connect(b, plate, 1, BK_PATCH_IO, or_);
    bk_patch_connect(b, bass, 0, BK_PATCH_IO, ol);
    bk_patch_connect(b, bass, 1, BK_PATCH_IO, or_);
    const bk_unit_class *c = bk_patch_build(b);
    if (!c) { fprintf(stderr, "split: %s\n", bk_patch_error(b)); bk_patch_builder_free(b); }
    return c;
}

static void free_instrument(instrument *in) {
    bk_patch_class_free(in->inst);
    bk_poly_class_free(in->keys_poly);
    bk_poly_class_free(in->bass_poly);
    bk_patch_class_free(in->keys);
    bk_patch_class_free(in->soft);
    bk_patch_class_free(in->hard);
    bk_patch_class_free(in->air);
}

/* ── The piece ────────────────────────────────────────────────────── */

typedef struct { int frame, on; float note, vel; } event;

static int by_frame(const void *a, const void *b) {
    const event *x = (const event *)a, *y = (const event *)b;
    if (x->frame != y->frame) return x->frame < y->frame ? -1 : 1;
    return x->on - y->on;   /* note-offs first at the same frame */
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "layers.wav";
    const float beat = 60.0f / 90.0f * SR;                 /* 90 BPM */
    static const int chords[4][4] = {
        { 60, 64, 67, 71 },   /* Cmaj7 */
        { 57, 60, 64, 67 },   /* Am7   */
        { 53, 57, 60, 64 },   /* Fmaj7 */
        { 55, 59, 62, 65 },   /* G7    */
    };
    static const int roots[4] = { 36, 45, 41, 43 };       /* C2 A2 F2 G2 */
    static const int walks[4] = { 43, 40, 45, 38 };       /* passing notes on beat 4 */
    const int bars = 8;

    event ev[256];
    int ne = 0;
    for (int bar = 0; bar < bars; bar++) {
        int c = bar % 4;
        int t0 = (int)(bar * 4 * beat);
        float vel = bar < 4 ? 0.35f : 0.95f;
        for (int k = 0; k < 4; k++) {
            ev[ne++] = (event){ t0, 1, (float)chords[c][k], vel };
            ev[ne++] = (event){ t0 + (int)(3.5f * beat), 0, (float)chords[c][k], 0 };
        }
        /* bass: root held, the passing note overlaps it (a legato slide) */
        ev[ne++] = (event){ t0, 1, (float)roots[c], 0.9f };
        ev[ne++] = (event){ t0 + (int)(3.0f * beat), 1, (float)walks[c], 0.9f };
        ev[ne++] = (event){ t0 + (int)(3.1f * beat), 0, (float)roots[c], 0 };
        ev[ne++] = (event){ t0 + (int)(3.95f * beat), 0, (float)walks[c], 0 };
    }
    qsort(ev, (size_t)ne, sizeof(event), by_frame);
    const int frames = (int)(bars * 4 * beat) + 4 * SR;

    instrument in = { 0 };
    in.inst = build_instrument(&in);
    if (!in.inst) { free_instrument(&in); return 1; }
    void *u = bk_unit_new(in.inst, SR);
    if (!u) { free_instrument(&in); return 1; }

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); bk_unit_free(u); free_instrument(&in); return 1; }
    write_header(f, frames);

    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    int e = 0;
    for (int pos = 0; pos < frames; ) {
        while (e < ne && ev[e].frame <= pos) {
            float hz = bk_note_to_hz(ev[e].note);
            if (ev[e].on) in.inst->note_on(u, hz, ev[e].vel);
            else in.inst->note_off(u, hz);
            e++;
        }
        /* render up to the next event so notes land on their frame */
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        if (e < ne && ev[e].frame - pos < n) n = ev[e].frame - pos;
        in.inst->process(u, NULL, (float *[]){ ol, or_ }, n);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
        pos += n;
    }
    fclose(f);
    bk_unit_free(u);
    free_instrument(&in);
    printf("wrote %s (peak %.2f)\n", path, peak);
    return 0;
}
