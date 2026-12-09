/*
 * A small song mixed with bk_mixer: channel strips grouped into a drum
 * bus, two send/return buses (a plate and an echo that also feeds the
 * plate), and a master with glue compression and a limiter. Renders to
 * a WAV file.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   kick ──┐
 *   snare ─┼─ drums bus ─────────────────────┐
 *   hat ───┘                                 │
 *   keys (pad poly) ─────────────────────────┼─ master: glue ─ limiter ─ out
 *   bass (legato sub): duck, keyed by the kick ┤
 *   verb bus: plate, 100 % wet  ◀── snare, keys, echo
 *   echo bus: delay, 100 % wet  ◀── hat, keys
 *
 * The mix moves like a mix would, by setting the mixer's params while it
 * plays: the keys fade in over the first two bars, the drums enter at
 * bar 3, bar 7 solos the drum bus (the keys' reverb tail keeps ringing,
 * since returns are never silenced by solo), bar 8 brings everything back.
 *
 * Usage: mixdown [out.wav]
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"

#define SR    48000
#define BLOCK 128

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

typedef struct { int kick, snare, hat, keys, bass, drums, verb, echo, duck, glue, lufs; } strips;

static const bk_unit_class *build_mix(const bk_unit_class *pad, const bk_unit_class *bass, strips *s) {
    bk_mixer_builder *m = bk_mixer_builder_new("mixdown", "Mixdown");
    s->drums = bk_mixer_add_bus(m, "drums", BK_MIXER_MASTER);
    s->verb  = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    s->echo  = bk_mixer_add_bus(m, "echo", BK_MIXER_MASTER);
    s->kick  = bk_mixer_add_source(m, "kick", &bk_kick_class, s->drums);
    s->snare = bk_mixer_add_source(m, "snare", &bk_snare_class, s->drums);
    s->hat   = bk_mixer_add_source(m, "hat", &bk_hat_class, s->drums);
    s->keys  = bk_mixer_add_source(m, "keys", pad, BK_MIXER_MASTER);
    s->bass  = bk_mixer_add_source(m, "bass", bass, BK_MIXER_MASTER);

    /* sources */
    bk_mixer_source_set(m, s->bass, bk_poly_param_index(bass, BK_POLY_MODE), BK_POLY_MODE_LEGATO);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_GLIDE, 0.05f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_OCTAVE, 0.0f);
    bk_mixer_source_set(m, s->bass, BK_SUB_OSC_SHAPE, 0.25f);
    bk_mixer_source_set(m, s->hat, BK_HAT_DECAY, 0.05f);

    /* strips */
    bk_mixer_set(m, s->kick, BK_MIXER_LEVEL, -3.0f);
    bk_mixer_set(m, s->snare, BK_MIXER_LEVEL, -6.0f);
    bk_mixer_set(m, s->snare, BK_MIXER_PAN, -0.1f);
    bk_mixer_set(m, s->hat, BK_MIXER_LEVEL, -14.0f);
    bk_mixer_set(m, s->hat, BK_MIXER_PAN, 0.35f);
    bk_mixer_set(m, s->drums, BK_MIXER_LEVEL, -2.0f);
    bk_mixer_set(m, s->keys, BK_MIXER_LEVEL, -80.0f);       /* faded in while playing */
    bk_mixer_set(m, s->bass, BK_MIXER_LEVEL, -7.0f);

    /* returns: fully wet effects, the return level on the bus fader */
    int plate = bk_mixer_insert(m, s->verb, &bk_plate_class, "plate");
    bk_mixer_insert_set(m, plate, BK_PLATE_MIX, 1.0f);
    bk_mixer_insert_set(m, plate, BK_PLATE_DECAY, 0.8f);
    bk_mixer_expose_insert(m, plate, BK_PLATE_DECAY);
    int delay = bk_mixer_insert(m, s->echo, &bk_delay_class, "delay");   /* mono: runs as a pair */
    bk_mixer_insert_set(m, delay, BK_DELAY_MIX, 1.0f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TIME, bk_beats_to_seconds(0.75f, 100.0f));
    bk_mixer_insert_set(m, delay, BK_DELAY_FEEDBACK, 0.35f);
    bk_mixer_insert_set(m, delay, BK_DELAY_TONE, 3500.0f);
    bk_mixer_set(m, s->verb, BK_MIXER_LEVEL, -4.0f);
    bk_mixer_set(m, s->echo, BK_MIXER_LEVEL, -6.0f);

    /* sends */
    bk_mixer_send(m, s->snare, s->verb, -10.0f, 0);
    bk_mixer_send(m, s->keys, s->verb, -6.0f, 0);
    bk_mixer_send(m, s->keys, s->echo, -14.0f, 0);
    bk_mixer_send(m, s->hat, s->echo, -8.0f, 0);
    bk_mixer_send(m, s->echo, s->verb, -8.0f, 0);   /* echoes into the plate */

    /* sidechain: the kick pushes the bass down, so the two don't pile up */
    int duck = s->duck = bk_mixer_insert(m, s->bass, &bk_compressor_class, "duck");
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_THRESHOLD, -24.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RATIO, 6.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_ATTACK, 0.001f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RELEASE, 0.12f);
    bk_mixer_sidechain(m, duck, s->kick, 1);   /* pre-fader: the kick's fader doesn't move it */

    /* master: glue, then the limiter last */
    int glue = s->glue = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_THRESHOLD, -14.0f);
    bk_mixer_insert_set(m, glue, BK_GLUE_COMPRESSOR_RATIO, 2.0f);
    int lim = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_maximizer_class, "limiter");
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_DRIVE, 3.0f);
    bk_mixer_insert_set(m, lim, BK_MAXIMIZER_CEILING, -1.0f);
    /* and a loudness meter after everything, to see what a delivery check would */
    s->lufs = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_loudness_meter_class, "lufs");

    const bk_unit_class *c = bk_mixer_build(m);
    if (!c) { fprintf(stderr, "mixer: %s\n", bk_mixer_error(m)); bk_mixer_builder_free(m); }
    return c;
}

/* ── The song ─────────────────────────────────────────────────────── */

typedef struct { int frame, strip, on; float note, vel; } event;

static int by_frame(const void *a, const void *b) {
    const event *x = (const event *)a, *y = (const event *)b;
    if (x->frame != y->frame) return x->frame < y->frame ? -1 : 1;
    return x->on - y->on;   /* note-offs first */
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "mixdown.wav";
    const float sixteenth = 60.0f / 100.0f / 4.0f * SR;   /* 100 BPM */
    const int bar = (int)(16 * sixteenth);
    const int bars = 8;
    const int frames = bars * bar + 5 * SR;

    const bk_unit_class *pad = bk_pad_build();
    const bk_unit_class *bass = bk_poly_build(&bk_sub_osc_class, 2, "bass", "Bass");
    strips s;
    const bk_unit_class *mix = pad && bass ? build_mix(pad, bass, &s) : NULL;
    void *u = mix ? bk_unit_new(mix, SR) : NULL;
    FILE *f = u ? fopen(path, "wb") : NULL;
    if (!f) {
        if (u) perror(path);
        bk_unit_free(u);
        bk_mixer_class_free(mix);
        bk_poly_class_free(bass);
        bk_chord_instrument_free(pad);
        return 1;
    }

    static const int chords[4][4] = {
        { 57, 60, 64, 67 }, { 53, 57, 60, 64 }, { 55, 59, 62, 65 }, { 52, 55, 59, 62 },
    };
    static const int roots[4] = { 33, 29, 31, 28 };
    static event ev[2048];
    int ne = 0;
    for (int b = 0; b < bars; b++) {
        int c = b % 4, t0 = b * bar;
        for (int k = 0; k < 4; k++) {
            ev[ne++] = (event){ t0, s.keys, 1, (float)chords[c][k], 0.8f };
            ev[ne++] = (event){ t0 + bar - (int)sixteenth, s.keys, 0, (float)chords[c][k], 0 };
        }
        for (int q = 0; q < 4; q++) {   /* bass on the beats, octave jump on 3 */
            float n = (float)(roots[c] + (q == 2 ? 12 : 0));
            int t = t0 + (int)(q * 4 * sixteenth);
            ev[ne++] = (event){ t, s.bass, 1, n, 0.9f };
            ev[ne++] = (event){ t + (int)(3.5f * sixteenth), s.bass, 0, n, 0 };
        }
        if (b < 2) continue;
        for (int i = 0; i < 16; i++) {
            int t = t0 + (int)(i * sixteenth);
            if (i % 8 == 0 || i == 10) ev[ne++] = (event){ t, s.kick, 1, 60.0f, 1.0f };
            if (i % 8 == 4) ev[ne++] = (event){ t, s.snare, 1, 60.0f, 0.9f };
            if (i % 2 == 0) ev[ne++] = (event){ t, s.hat, 1, 60.0f, i % 4 == 0 ? 0.9f : 0.6f };
        }
    }
    qsort(ev, (size_t)ne, sizeof(event), by_frame);

    const int keys_level = bk_mixer_param_index(mix, s.keys, BK_MIXER_LEVEL);
    const int drums_solo = bk_mixer_param_index(mix, s.drums, BK_MIXER_SOLO);
    write_header(f, frames);
    float ol[BLOCK], or_[BLOCK], peak = 0.0f;
    /* The host's clock: the mixer passes it to every tempo-aware unit. */
    bk_transport tp = { 100.0, 0.0, 1, 4, 4 };
    bk_event block_ev[64];
    int e = 0;
    for (int pos = 0; pos < frames; pos += BLOCK) {
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        int nb = 0;
        /* automation, once per block, at its first sample */
        float t = (float)pos / (float)(2 * bar);
        block_ev[nb++] = (bk_event){ 0, BK_EVENT_PARAM, 0, keys_level,
                                     t < 1.0f ? -40.0f + 31.0f * t : -9.0f, 0.0f };
        block_ev[nb++] = (bk_event){ 0, BK_EVENT_PARAM, 0, drums_solo,
                                     pos >= 6 * bar && pos < 7 * bar ? 1.0f : 0.0f, 0.0f };
        /* notes at their exact samples, addressed to their strips */
        while (e < ne && ev[e].frame < pos + n && nb < 64) {
            block_ev[nb++] = (bk_event){ ev[e].frame - pos,
                                         (int16_t)(ev[e].on ? BK_EVENT_NOTE_ON : BK_EVENT_NOTE_OFF),
                                         (int16_t)ev[e].strip, 0, bk_note_to_hz(ev[e].note), ev[e].vel };
            e++;
        }
        bk_unit_process_events(mix, u, NULL, (float *[]){ ol, or_ }, n, block_ev, nb, &tp);
        bk_transport_advance(&tp, n, SR);
        for (int i = 0; i < n; i++) {
            peak = fmaxf(peak, fmaxf(fabsf(ol[i]), fabsf(or_[i])));
            put_sample(f, ol[i]);
            put_sample(f, or_[i]);
        }
    }
    fclose(f);

    /* the meters, as a host's UI thread would read them */
    static const char *const names[] = { "master", "drums", "verb", "echo", "kick", "snare", "hat", "keys", "bass" };
    printf("%-7s %9s %9s %9s %6s\n", "strip", "max peak", "pre max", "rms", "corr");
    for (int k = 0; k < 9; k++) {
        bk_level_reading post, pre;
        bk_stereo_reading st;
        bk_mixer_meter_level(mix, u, k, 0, NULL, &post);
        bk_mixer_meter_level(mix, u, k, 1, NULL, &pre);
        bk_mixer_meter_stereo(mix, u, k, 0, NULL, &st);
        printf("%-7s %+8.1f  %+8.1f  %+8.1f  %+5.2f\n", names[k],
               fmaxf(post.max_peak[0], post.max_peak[1]), fmaxf(pre.max_peak[0], pre.max_peak[1]),
               fmaxf(post.rms[0], post.rms[1]), st.correlation);
    }
    bk_meter_kind kind;
    const bk_unit_class *gc = bk_mixer_insert_class(mix, s.glue);
    bk_dynamics_reading gr;
    bk_gr_meter_read((const bk_gr_meter *)gc->meter(bk_mixer_insert_unit(mix, u, s.glue, 0), 0, &kind), NULL, &gr);
    const bk_unit_class *dc = bk_mixer_insert_class(mix, s.duck);
    bk_dynamics_reading dg;
    bk_gr_meter_read((const bk_gr_meter *)dc->meter(bk_mixer_insert_unit(mix, u, s.duck, 0), 0, &kind), NULL, &dg);
    bk_loudness_reading lr;
    bk_loudness_meter_read(&((bk_loudness_meter_unit *)bk_mixer_insert_unit(mix, u, s.lufs, 0))->meter, NULL, &lr);
    printf("bass duck (kick sidechain): deepest gain reduction %.1f dB\n", dg.max_gain_reduction);
    printf("glue: deepest gain reduction %.1f dB\n", gr.max_gain_reduction);
    printf("loudness: integrated %.1f LUFS, range %.1f LU, max short-term %.1f LUFS, true peak %.1f dBTP\n",
           lr.integrated, lr.range, lr.max_short_term, fmaxf(lr.true_peak[0], lr.true_peak[1]));
    bk_unit_free(u);
    bk_mixer_class_free(mix);
    bk_poly_class_free(bass);
    bk_chord_instrument_free(pad);
    printf("wrote %s (peak %.2f)\n", path, peak);
    return 0;
}
